//-----------------------------------------------------------------------------
//
// SmartReckoning instrumentation (Master's thesis, KTU, T. Dogan)
// See sr_instrument.h for an overview.
//
// Output files (one set per map, in sr_logdir):
//   <stamp>_[<sr_logtag>_]<map>_stats.csv     one row per second: packets, bytes, messages
//                               per traffic category, monster counts
//   <stamp>_<map>_commands.csv  written at map end: totals per command type
//                               and category
//   <stamp>_<map>_monsters.csv  one row per awake monster per logged tic; the
//                               msgs/bytes/move_* columns cover the interval
//                               since the previous logged tic
//   <stamp>_<map>_players.csv   one row per in-game player per logged tic
//
// Byte counts are payload bytes written into client buffers before Huffman
// compression, summed over all receiving clients. Packet "wire" bytes are the
// UDP payload after Huffman compression.
//
//-----------------------------------------------------------------------------

#include "sr_instrument.h"

#include "actor.h"
#include "c_cvars.h"
#include "c_dispatch.h"
#include "d_player.h"
#include "doomstat.h"
#include "g_level.h"
#include "info.h"
#include "m_fixed.h"
#include "network.h"
#include "p_local.h"
#include "m_bbox.h"
#include "r_state.h"
#include "sv_main.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

//*****************************************************************************
//	CONSOLE VARIABLES

CVAR( Bool, sr_log, false, 0 )
CVAR( String, sr_logdir, "sr_logs", 0 )
CVAR( String, sr_logtag, "", 0 )
CVAR( Bool, sr_log_monsters, true, 0 )
CVAR( Bool, sr_log_players, true, 0 )
CVAR( Int, sr_log_every, 1, 0 )
CVAR( Bool, sr_log_decisions, true, 0 )
CVAR( Int, sr_runseconds, 0, 0 )

//*****************************************************************************
//	DATA

static const char *const g_CategoryNames[NUM_SRCATEGORIES] =
{
	"monster", "missile", "player", "otheractor", "world"
};

struct SRCounter
{
	unsigned long long msgs = 0;
	unsigned long long bytes = 0;

	void add( unsigned long long b ) { msgs++; bytes += b; }
};

// Per-actor traffic since the last logged tic (see sr_log_every).
struct SRActorTic
{
	SRCounter all;			// every command attributed to this actor
	unsigned int moveMsgs = 0;	// MoveThing / MoveThingExact messages
	unsigned int moveBits = 0;	// OR of their CM_* bits
};

// The actor currently being "blamed" for outgoing commands.
static const AActor *g_CurrentActor = nullptr;

// Totals since the map started.
static SRCounter g_MapCategory[NUM_SRCATEGORIES];
static std::map<std::string, SRCounter> g_MapCommands[NUM_SRCATEGORIES];
static SRCounter g_MapPackets;			// msgs = packets, bytes = raw bytes
static unsigned long long g_MapWireBytes = 0;
static unsigned long long g_MapMonsterMoveMsgs = 0;
static unsigned long long g_MapMonsterDirChangeMsgs = 0;
static unsigned long long g_MapMonsterStuckDirChangeMsgs = 0;
static int g_MapStartTic = 0;

// Totals for the current one-second window.
static SRCounter g_SecCategory[NUM_SRCATEGORIES];
static SRCounter g_SecPackets;
static unsigned long long g_SecWireBytes = 0;
static unsigned long long g_SecMonsterMoveMsgs = 0;
static unsigned long long g_SecMonsterDirChangeMsgs = 0;
static unsigned long long g_SecMonsterMoveBytes = 0;
static unsigned long long g_SecMonsterStuckDirChangeMsgs = 0;

// Monsters that got a direction-change message this tic (cleared every tic).
// Only looked up for actors that are still alive, never dereferenced.
static std::unordered_set<const AActor *> g_TicDirChangeActors;

// Per-actor accumulators for the current tic, keyed by the actor pointer.
static std::unordered_map<const AActor *, SRActorTic> g_TicActors;

// The MoveThing message the next written command belongs to (see SR_OnMoveThing).
static const AActor *g_PendingMoveActor = nullptr;

// Output files.
static FILE *g_StatsFile = nullptr;
static FILE *g_MonstersFile = nullptr;
static FILE *g_PlayersFile = nullptr;
static FILE *g_DecisionsFile = nullptr;
static std::string g_FilePrefix;
static bool g_FilesOpen = false;

//*****************************************************************************
//	HELPERS

static bool sr_Active( )
{
	return sr_log && ( NETWORK_GetState( ) == NETSTATE_SERVER );
}

static SRCategory sr_Categorize( const AActor *actor )
{
	if ( actor == nullptr )
		return SRCAT_WORLD;
	if ( actor->player != nullptr )
		return SRCAT_PLAYER;
	if ( actor->flags & MF_MISSILE )
		return SRCAT_MISSILE;
	if ( actor->flags3 & MF3_ISMONSTER )
		return SRCAT_MONSTER;
	return SRCAT_OTHERACTOR;
}

static bool sr_IsLiveMonster( const AActor *actor )
{
	return ( actor->flags3 & MF3_ISMONSTER ) && ( actor->health > 0 ) && ( actor->player == nullptr );
}

// "Awake" = the monster has noticed a player or left its spawn state.
static bool sr_IsAwake( AActor *actor )
{
	return ( actor->target != nullptr ) || ( actor->InSpawnState( ) == false );
}

static double sr_Angle( angle_t a )
{
	return a * ( 360.0 / 4294967296.0 );
}

static void sr_MakeDir( const char *path )
{
#ifdef _WIN32
	_mkdir( path );
#else
	mkdir( path, 0755 );
#endif
}

static void sr_CloseFiles( )
{
	for ( FILE **f : { &g_StatsFile, &g_MonstersFile, &g_PlayersFile, &g_DecisionsFile } )
	{
		if ( *f != nullptr )
		{
			fclose( *f );
			*f = nullptr;
		}
	}
	g_FilesOpen = false;
}

static FILE *sr_OpenCsv( const char *suffix, const char *header )
{
	const std::string name = g_FilePrefix + "_" + suffix + ".csv";
	FILE *f = fopen( name.c_str( ), "w" );
	if ( f == nullptr )
	{
		Printf( "SmartReckoning: cannot open %s for writing\n", name.c_str( ));
		return nullptr;
	}
	setvbuf( f, nullptr, _IOFBF, 1 << 20 );
	fputs( header, f );
	fputc( '\n', f );
	return f;
}

static void sr_OpenFiles( )
{
	sr_CloseFiles( );

	const char *dir = sr_logdir.GetGenericRep( CVAR_String ).String;
	sr_MakeDir( dir );

	char stamp[32];
	const time_t now = time( nullptr );
	strftime( stamp, sizeof( stamp ), "%Y%m%d-%H%M%S", localtime( &now ));
	const char *tag = sr_logtag.GetGenericRep( CVAR_String ).String;
	g_FilePrefix = std::string( dir ) + "/" + stamp + "_";
	if ( tag[0] != '\0' )
		g_FilePrefix += std::string( tag ) + "_";
	g_FilePrefix += level.mapname;

	std::string statsHeader = "tic,second,clients,monsters_alive,monsters_awake,packets,raw_bytes,wire_bytes";
	for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
	{
		statsHeader += std::string( "," ) + g_CategoryNames[c] + "_msgs";
		statsHeader += std::string( "," ) + g_CategoryNames[c] + "_bytes";
	}
	statsHeader += ",monster_move_msgs,monster_dirchange_msgs,monster_move_bytes,monster_stuck_dirchange_msgs";
	g_StatsFile = sr_OpenCsv( "stats", statsHeader.c_str( ));

	if ( sr_log_monsters )
		g_MonstersFile = sr_OpenCsv( "monsters",
			"tic,netid,type,x,y,z,velx,vely,velz,angle,movedir,movecount,reactiontime,"
			"health,target,target_dist,sprite,frame,msgs,bytes,move_msgs,move_bits" );

	if ( sr_log_players )
		g_PlayersFile = sr_OpenCsv( "players",
			"tic,player,netid,x,y,z,velx,vely,velz,angle,pitch,health,buttons" );

	if ( sr_log_decisions )
		g_DecisionsFile = sr_OpenCsv( "decisions",
			"tic,netid,type,x,y,z,speed,old_dir,new_dir,movecount,timer_expired,"
			"blocked_line,blocked_mobj,blocked_by_monster,free_mask,free_count,near64,near128,"
			"target,target_is_player,target_dx,target_dy,target_dist,chasegoal,frightened,moved" );

	g_FilesOpen = true;
	Printf( "SmartReckoning: logging to %s_*.csv\n", g_FilePrefix.c_str( ));
}

static void sr_ResetSecond( )
{
	for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
		g_SecCategory[c] = SRCounter( );
	g_SecPackets = SRCounter( );
	g_SecWireBytes = 0;
	g_SecMonsterMoveMsgs = 0;
	g_SecMonsterDirChangeMsgs = 0;
	g_SecMonsterMoveBytes = 0;
	g_SecMonsterStuckDirChangeMsgs = 0;
}

static void sr_ResetMap( )
{
	for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
	{
		g_MapCategory[c] = SRCounter( );
		g_MapCommands[c].clear( );
	}
	g_MapPackets = SRCounter( );
	g_MapWireBytes = 0;
	g_MapMonsterMoveMsgs = 0;
	g_MapMonsterDirChangeMsgs = 0;
	g_MapMonsterStuckDirChangeMsgs = 0;
	g_MapStartTic = gametic;
	g_TicDirChangeActors.clear( );
	g_TicActors.clear( );
	sr_ResetSecond( );
}

static void sr_WriteCommandSummary( )
{
	if ( g_FilePrefix.empty( ))
		return;

	FILE *f = sr_OpenCsv( "commands", "category,command,msgs,bytes" );
	if ( f == nullptr )
		return;

	for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
		for ( const auto &entry : g_MapCommands[c] )
			fprintf( f, "%s,%s,%llu,%llu\n", g_CategoryNames[c], entry.first.c_str( ), entry.second.msgs, entry.second.bytes );

	fclose( f );
}

//*****************************************************************************
//	HOOKS

SRActorScope::SRActorScope( const AActor *actor ) : _previous( g_CurrentActor )
{
	g_CurrentActor = actor;
}

SRActorScope::~SRActorScope( )
{
	g_CurrentActor = _previous;
}

void SR_OnCommandWritten( const char *commandName, unsigned int bytes )
{
	if ( sr_Active( ) == false )
		return;

	// A MoveThing message is attributed to the actor it describes, even if
	// some other actor's code caused it.
	const AActor *actor = ( g_PendingMoveActor != nullptr ) ? g_PendingMoveActor : g_CurrentActor;
	const SRCategory cat = sr_Categorize( actor );

	g_MapCategory[cat].add( bytes );
	g_SecCategory[cat].add( bytes );
	g_MapCommands[cat][commandName].add( bytes );

	if ( actor != nullptr )
		g_TicActors[actor].all.add( bytes );

	if (( g_PendingMoveActor != nullptr ) && ( cat == SRCAT_MONSTER ))
		g_SecMonsterMoveBytes += bytes;
}

void SR_OnMoveThing( const AActor *actor, unsigned int bits, bool exact, bool toAll )
{
	if ( sr_Active( ) == false )
		return;

	if ( toAll && ( actor->flags3 & MF3_ISMONSTER ) && ( actor->player == nullptr ))
	{
		g_MapMonsterMoveMsgs++;
		g_SecMonsterMoveMsgs++;
		if ( bits & CM_MOVEDIR )
		{
			g_MapMonsterDirChangeMsgs++;
			g_SecMonsterDirChangeMsgs++;
			g_TicDirChangeActors.insert( actor );
		}
	}

	SRActorTic &t = g_TicActors[actor];
	t.moveMsgs++;
	t.moveBits |= bits;
}

void SR_SetPendingMoveActor( const AActor *actor )
{
	g_PendingMoveActor = actor;
}

void SR_OnPacketSent( unsigned int rawBytes, unsigned int wireBytes )
{
	if ( sr_Active( ) == false )
		return;

	g_MapPackets.add( rawBytes );
	g_SecPackets.add( rawBytes );
	g_MapWireBytes += wireBytes;
	g_SecWireBytes += wireBytes;
}

void SR_MapStarted( )
{
	if ( g_FilesOpen )
		sr_WriteCommandSummary( );
	sr_CloseFiles( );
	sr_ResetMap( );
}

void SR_Shutdown( )
{
	if ( g_FilesOpen )
		sr_WriteCommandSummary( );
	sr_CloseFiles( );
}

void SR_Tick( )
{
	if ( sr_Active( ) == false )
	{
		if ( g_FilesOpen )
			SR_Shutdown( );
		g_TicActors.clear( );
		g_TicDirChangeActors.clear( );
		return;
	}

	if ( g_FilesOpen == false )
	{
		sr_ResetMap( );
		sr_OpenFiles( );
	}

	const int tic = gametic - g_MapStartTic;
	const int every = ( sr_log_every < 1 ) ? 1 : *sr_log_every;
	const bool logTrajectories = ( tic % every ) == 0;

	unsigned int alive = 0, awake = 0;
	{
		TThinkerIterator<AActor> it;
		AActor *mo;
		while (( mo = it.Next( )) != nullptr )
		{
			if ( sr_IsLiveMonster( mo ) == false )
				continue;

			alive++;

			// A direction change for a monster that did not move at all this
			// tic (PrevX/PrevY are set at the start of AActor::Tick).
			if (( g_TicDirChangeActors.count( mo ) != 0 ) && ( mo->x == mo->PrevX ) && ( mo->y == mo->PrevY ))
			{
				g_MapMonsterStuckDirChangeMsgs++;
				g_SecMonsterStuckDirChangeMsgs++;
			}

			if ( sr_IsAwake( mo ) == false )
				continue;
			awake++;

			if (( g_MonstersFile == nullptr ) || ( logTrajectories == false ))
				continue;

			const SRActorTic *t = nullptr;
			const auto found = g_TicActors.find( mo );
			if ( found != g_TicActors.end( ))
				t = &found->second;

			double targetDist = -1;
			int targetId = -1;
			if ( mo->target != nullptr )
			{
				targetId = mo->target->NetID;
				const double dx = FIXED2DBL( mo->target->x - mo->x );
				const double dy = FIXED2DBL( mo->target->y - mo->y );
				targetDist = sqrt( dx * dx + dy * dy );
			}

			const char *sprite = "----";
			char frame = '?';
			if ( mo->state != nullptr )
			{
				if ( mo->state->sprite < sprites.Size( ))
					sprite = sprites[mo->state->sprite].name;
				frame = 'A' + mo->state->Frame;
			}

			fprintf( g_MonstersFile,
				"%d,%u,%s,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f,%d,%d,%d,%d,%d,%.2f,%.4s,%c,%llu,%llu,%u,%u\n",
				tic, mo->NetID, mo->GetClass( )->TypeName.GetChars( ),
				FIXED2DBL( mo->x ), FIXED2DBL( mo->y ), FIXED2DBL( mo->z ),
				FIXED2DBL( mo->velx ), FIXED2DBL( mo->vely ), FIXED2DBL( mo->velz ),
				sr_Angle( mo->angle ), mo->movedir, mo->movecount, mo->reactiontime,
				mo->health, targetId, targetDist, sprite, frame,
				t ? t->all.msgs : 0ULL, t ? t->all.bytes : 0ULL,
				t ? t->moveMsgs : 0U, t ? t->moveBits : 0U );
		}
	}

	if (( g_PlayersFile != nullptr ) && logTrajectories )
	{
		for ( int i = 0; i < MAXPLAYERS; i++ )
		{
			if (( playeringame[i] == false ) || ( players[i].mo == nullptr ) || players[i].bSpectating )
				continue;

			const AActor *mo = players[i].mo;
			fprintf( g_PlayersFile, "%d,%d,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%d,%u\n",
				tic, i, mo->NetID,
				FIXED2DBL( mo->x ), FIXED2DBL( mo->y ), FIXED2DBL( mo->z ),
				FIXED2DBL( mo->velx ), FIXED2DBL( mo->vely ), FIXED2DBL( mo->velz ),
				sr_Angle( mo->angle ), sr_Angle( mo->pitch ), mo->health,
				static_cast<unsigned int>( players[i].cmd.ucmd.buttons ));
		}
	}

	// Once per second (35 tics) write a stats row.
	if (( tic > 0 ) && (( tic % TICRATE ) == 0 ) && ( g_StatsFile != nullptr ))
	{
		fprintf( g_StatsFile, "%d,%d,%lu,%u,%u,%llu,%llu,%llu",
			tic, tic / TICRATE, SERVER_CalcNumConnectedClients( ), alive, awake,
			g_SecPackets.msgs, g_SecPackets.bytes, g_SecWireBytes );
		for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
			fprintf( g_StatsFile, ",%llu,%llu", g_SecCategory[c].msgs, g_SecCategory[c].bytes );
		fprintf( g_StatsFile, ",%llu,%llu,%llu,%llu\n", g_SecMonsterMoveMsgs, g_SecMonsterDirChangeMsgs, g_SecMonsterMoveBytes, g_SecMonsterStuckDirChangeMsgs );
		fflush( g_StatsFile );
		sr_ResetSecond( );
	}

	// Unattended runs: close the logs and quit after sr_runseconds of map time.
	if (( sr_runseconds > 0 ) && ( tic >= sr_runseconds * TICRATE ))
	{
		Printf( "SmartReckoning: sr_runseconds (%d) reached, writing logs and quitting\n", *sr_runseconds );
		C_DoCommand( "sr_stats" );
		SR_Shutdown( );
		sr_runseconds = 0;
		sr_log = false;	// so no new log set is opened before quitting
		AddCommandString( const_cast<char *>( "quit" ));
		return;
	}

	// Per-actor message counts cover the interval since the last logged tic,
	// so with sr_log_every N > 1 no message is lost from the trajectory file.
	if ( logTrajectories )
		g_TicActors.clear( );
	g_TicDirChangeActors.clear( );
}

//*****************************************************************************
//	DIRECTION DECISIONS

// Same tables as p_enemy.cpp (Doom's 8 movement directions, east = 0, counter-clockwise).
static const fixed_t g_SRxspeed[8] = { FRACUNIT, 46341, 0, -46341, -FRACUNIT, -46341, 0, 46341 };
static const fixed_t g_SRyspeed[8] = { 0, 46341, FRACUNIT, 46341, 0, -46341, -FRACUNIT, -46341 };

SRDecisionScope::SRDecisionScope( AActor *actor ) : _actor( actor ), _active( false )
{
	if (( sr_Active( ) == false ) || ( sr_log_decisions == false ) || ( g_DecisionsFile == nullptr ) || ( actor == nullptr ))
		return;
	_active = true;

	_x = actor->x;
	_y = actor->y;
	_oldDir = actor->movedir;
	_moveCount = actor->movecount;

	// What stopped the previous move (set by P_TryMove inside P_Move).
	_blockedLine = ( actor->BlockingLine != nullptr );
	_blockedMobj = ( actor->BlockingMobj != nullptr );
	_blockedByMonster = _blockedMobj && ( actor->BlockingMobj->flags3 & MF3_ISMONSTER );

	// Which of the 8 directions are free for one step at the monster's speed.
	// P_CheckMove does not move the actor and uses no random numbers; it only
	// overwrites BlockingMobj / BlockingLine / spechit, which are restored.
	AActor *const savedMobj = actor->BlockingMobj;
	line_t *const savedLine = actor->BlockingLine;
	TArray<line_t *> savedSpechit = spechit;
	_freeMask = 0;
	const fixed_t speed = actor->Speed;
	for ( int d = 0; d < 8; d++ )
	{
		const fixed_t tx = actor->x + FixedMul( speed, g_SRxspeed[d] );
		const fixed_t ty = actor->y + FixedMul( speed, g_SRyspeed[d] );
		if ( P_CheckMove( actor, tx, ty ))
			_freeMask |= 1u << d;
	}
	actor->BlockingMobj = savedMobj;
	actor->BlockingLine = savedLine;
	spechit = savedSpechit;

	// Crowding: other live monsters within 64 and 128 map units.
	_near64 = _near128 = 0;
	FBlockThingsIterator it( FBoundingBox( actor->x, actor->y, 128 * FRACUNIT ));
	AActor *other;
	while (( other = it.Next( )) != nullptr )
	{
		if (( other == actor ) || ( sr_IsLiveMonster( other ) == false ))
			continue;
		const double dx = FIXED2DBL( other->x - actor->x );
		const double dy = FIXED2DBL( other->y - actor->y );
		const double d2 = dx * dx + dy * dy;
		if ( d2 <= 128.0 * 128.0 )
		{
			_near128++;
			if ( d2 <= 64.0 * 64.0 )
				_near64++;
		}
	}
}

SRDecisionScope::~SRDecisionScope( )
{
	if (( _active == false ) || ( g_DecisionsFile == nullptr ))
		return;

	AActor *a = _actor;
	const AActor *t = a->target;
	int targetId = -1, targetIsPlayer = 0;
	double tdx = 0, tdy = 0, tdist = -1;
	if ( t != nullptr )
	{
		targetId = t->NetID;
		targetIsPlayer = ( t->player != nullptr );
		tdx = FIXED2DBL( t->x - _x );
		tdy = FIXED2DBL( t->y - _y );
		tdist = sqrt( tdx * tdx + tdy * tdy );
	}

	unsigned int freeCount = 0;
	for ( int d = 0; d < 8; d++ )
		freeCount += ( _freeMask >> d ) & 1;

	fprintf( g_DecisionsFile,
		"%d,%u,%s,%.4f,%.4f,%.4f,%.3f,%d,%d,%d,%d,%d,%d,%d,%u,%u,%d,%d,%d,%d,%.4f,%.4f,%.2f,%d,%d,%d\n",
		gametic - g_MapStartTic, a->NetID, a->GetClass( )->TypeName.GetChars( ),
		FIXED2DBL( _x ), FIXED2DBL( _y ), FIXED2DBL( a->z ), FIXED2DBL( a->Speed ),
		_oldDir, a->movedir, _moveCount, _moveCount < 0,
		_blockedLine, _blockedMobj, _blockedByMonster, _freeMask, freeCount, _near64, _near128,
		targetId, targetIsPlayer, tdx, tdy, tdist,
		( a->flags5 & MF5_CHASEGOAL ) != 0, ( a->flags4 & MF4_FRIGHTENED ) != 0,
		( a->x != _x ) || ( a->y != _y ));
}

//*****************************************************************************
//	CONSOLE COMMANDS

CCMD( sr_stats )
{
	if ( NETWORK_GetState( ) != NETSTATE_SERVER )
		return;

	if ( sr_log == false )
	{
		Printf( "SmartReckoning: measurement is off (set sr_log 1)\n" );
		return;
	}

	const double seconds = double( gametic - g_MapStartTic ) / TICRATE;
	Printf( "SmartReckoning traffic since map start (%.1f s):\n", seconds );
	Printf( "  packets: %llu, raw %llu bytes, on the wire %llu bytes (%.2f KB/s)\n",
		g_MapPackets.msgs, g_MapPackets.bytes, g_MapWireBytes,
		seconds > 0 ? g_MapWireBytes / 1024.0 / seconds : 0.0 );

	for ( int c = 0; c < NUM_SRCATEGORIES; c++ )
		Printf( "  %-10s %10llu msgs %12llu bytes\n", g_CategoryNames[c], g_MapCategory[c].msgs, g_MapCategory[c].bytes );

	Printf( "  monster MoveThing msgs: %llu (of which direction changes: %llu, for monsters that did not move: %llu)\n",
		g_MapMonsterMoveMsgs, g_MapMonsterDirChangeMsgs, g_MapMonsterStuckDirChangeMsgs );
}
