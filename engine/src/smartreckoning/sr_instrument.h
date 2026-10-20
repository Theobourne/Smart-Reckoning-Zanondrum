//-----------------------------------------------------------------------------
//
// SmartReckoning instrumentation (Master's thesis, KTU, T. Dogan)
//
// Server-side measurement of network traffic caused by monsters, and logging
// of monster / player trajectories for offline model training.
//
// The engine calls into this module from a handful of places (search the
// source for "[SR]"). Nothing here changes what the server sends: it only
// observes. With sr_log 0 (the default) every hook returns immediately.
//
// Console variables (set on the server command line, e.g. +sr_log 1):
//   sr_log            0/1   master switch for all measurement and logging
//   sr_logdir         path  output folder for CSV files (default "sr_logs")
//   sr_logtag         text  optional label added to the file names (e.g. "nuts")
//   sr_log_monsters   0/1   write the per-tic monster trajectory file
//   sr_log_players    0/1   write the per-tic player file
//   sr_log_every      N     write trajectories every N tics (default 1)
//
// Console commands:
//   sr_stats          print traffic totals since the map started
//
//-----------------------------------------------------------------------------

#ifndef __SR_INSTRUMENT_H__
#define __SR_INSTRUMENT_H__

class AActor;

// Traffic categories an outgoing server command can be attributed to.
enum SRCategory
{
	SRCAT_MONSTER,		// a live monster (MF3_ISMONSTER)
	SRCAT_MISSILE,		// a projectile (MF_MISSILE)
	SRCAT_PLAYER,		// a player's body
	SRCAT_OTHERACTOR,	// any other actor (items, decorations, corpses, ...)
	SRCAT_WORLD,		// not caused by an actor (sectors, scripts, scoreboard, ...)

	NUM_SRCATEGORIES
};

// RAII helper: while alive, every command sent is attributed to this actor.
// Nesting is allowed; the previous actor is restored on destruction.
class SRActorScope
{
	const AActor *_previous;
public:
	explicit SRActorScope( const AActor *actor );
	~SRActorScope( );
};

// Called by NetCommand for every command written into a client's buffer.
void	SR_OnCommandWritten( const char *commandName, unsigned int bytes );

// Called by SERVERCOMMANDS_MoveThing / MoveThingExact after the update bits
// have been finalised, i.e. only when a message is really sent. toAll is true
// for normal broadcasts and false for targeted ones (e.g. a joining client's
// full update); only broadcasts count towards the MoveThing statistics.
void	SR_OnMoveThing( const AActor *actor, unsigned int bits, bool exact, bool toAll );

// Brackets the actual send of a MoveThing message so its bytes are attributed
// to the actor it describes. Pass nullptr afterwards.
void	SR_SetPendingMoveActor( const AActor *actor );

// Called by NETWORK_LaunchPacket for every UDP packet the server sends.
void	SR_OnPacketSent( unsigned int rawBytes, unsigned int wireBytes );

// Called once per game tic on the server, after G_Ticker().
void	SR_Tick( );

// Called when a new map has been loaded, and when the server shuts down.
void	SR_MapStarted( );
void	SR_Shutdown( );

#endif	// __SR_INSTRUMENT_H__
