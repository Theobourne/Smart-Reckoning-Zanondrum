// a701547f4162dd965c25f082a55be2787310e6ea
//
// Hand-written to match the official Zandronum 3.2.1 release build
// (tag ZA_3.2.1, commit a701547f4162, 2025-08-04 21:40:18 UTC).

#define GIT_DESCRIPTION "ZA_3.2.1-0-a701547f4162"
#define GIT_HASH "a701547f4162dd965c25f082a55be2787310e6ea"
#define GIT_TIME "2025-08-04 17:40:18 -0400"
#define HG_REVISION_NUMBER 1754343618
#define HG_REVISION_HASH_STRING "a701547f4162"
#define HG_TIME "250804-2140"
//
// [SmartReckoning] Why this file is committed: the official build generates it
// from Mercurial history (tools/updaterevision). A plain source checkout has no
// .hg folder, so updaterevision leaves an existing file alone. The server only
// accepts clients whose version string (3.2.1-r250804-2140) and NETGAMEVERSION
// (HG_REVISION_NUMBER % 256) match, so these values must equal the official
// 3.2.1 release for the stock Windows client to connect.
