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
//   sr_runseconds     N     after N seconds of map time: write logs and quit (0 = off)
//   sr_shadow         0/1   shadow mode: run the direction model on every decision and
//                           count which MoveThing messages a model-equipped client
//                           would not need. Nothing that is sent changes.
//   sr_model          path  model file for shadow mode (from analysis/export_mlp.py)
//   sr_shared_rng     0/1   monster movement decisions draw their random numbers from
//                           a per-monster stream (monster ID, decision counter, slot)
//                           that a client could compute, instead of the global
//                           generator. This changes the game (monsters stay
//                           statistically the same); 0 = stock behaviour.
//   sr_shared_seed    N     seed mixed into the shared stream (vary between runs)
//   sr_log_decisions  0/1   write one row per monster direction decision
//                           (P_NewChaseDir): what the monster knew, what it chose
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

// Shared random numbers (sr_shared_rng). Each kind of draw in a decision has
// its own slot, so the numbers a decision will use are known before it runs.
enum SRRandomSlot
{
	SRSLOT_MOVECOUNT,		// P_TryWalk: steps until the next decision
	SRSLOT_SWAP,			// P_DoNewChaseDir: swap the two axis directions (> 200)
	SRSLOT_SWEEP,			// P_DoNewChaseDir: search order of the fallback sweep (& 1)
	SRSLOT_RCD_PLAYER,		// P_RandomChaseDir (friendly monsters, no target, ...)
	SRSLOT_RCD_SIGHT,
	SRSLOT_RCD_SWAP,
	SRSLOT_RCD_KEEP,
	SRSLOT_RCD_TURN,
	SRSLOT_RCD_DIR,
	SRSLOT_RCD_SWEEP,
	SRSLOT_RCD_MOVECOUNT,
};

bool	SR_SharedRngActive( const AActor *actor );
int		SR_SharedRandom( const AActor *actor, int slot );	// 0..255, like FRandom()

// Why P_NewChaseDir was called. Set by the call sites in p_enemy.cpp; it
// decides whether a client could know *when* the decision happens.
enum SRDecisionContext
{
	SRCTX_OTHER,		// any other caller (Hexen/Heretic specials, ...)
	SRCTX_CHASE,		// A_Chase: step counter ran out, or the step was blocked
	SRCTX_ATTACKED,		// A_Chase right after an attack ("do not attack twice")
	SRCTX_FLOORPIC,		// A_Chase undid a move that left the floor texture

	NUM_SRCONTEXTS
};

class SRDecisionContextScope
{
	int _previous;
public:
	explicit SRDecisionContextScope( SRDecisionContext context );
	~SRDecisionContextScope( );
};

// Records one monster direction decision. Put at the top of P_NewChaseDir:
// the constructor captures what the monster "knows" before deciding (position,
// old direction, target, which of the 8 directions are free, crowding, what
// blocked its last move); the destructor adds the direction it chose and
// writes the row. Purely observational: the free-direction test saves and
// restores everything it touches and uses no random numbers.
class SRDecisionScope
{
public:
	explicit SRDecisionScope( AActor *actor );
	~SRDecisionScope( );

private:
	AActor *_actor;
	bool _active;
	int _x, _y, _oldDir, _moveCount;
	unsigned int _freeMask;
	int _near64, _near128;
	int _blockedLine, _blockedMobj, _blockedByMonster;
	int _context;
	int _shared;			// shared random numbers in use for this decision
	int _diceSwap, _diceSweep;	// the decision's shared draws (-1 if not shared)

	// Shadow mode
	int _pred;				// model's direction, -1 if no model
	unsigned int _moveMsgs, _moveBytes;	// MoveThing traffic sent during this decision
	SRDecisionScope *_previous;

	friend void SR_OnCommandWritten( const char *, unsigned int );
	friend void SR_OnMoveThing( const AActor *, unsigned int, bool, bool );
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
