/* What a hostile player can make a host do, with the real server files:
 * - messages queued behind a fragmented one are bounded, in order, and freed;
 * - so are a download's file and blocks, on a reconnect or at shutdown too;
 * - what waits for a client is sent before a map change or shutdown;
 * - refused connects are not answered without end, whoever they claim to be from;
 * - one client's userinfo changes, or commands to the game, do not overflow the others.
 * Run under ASan and UBSan. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "../../src/server/server.h"

#define CHECK( x ) do { if ( !( x ) ) { printf( "FAIL %s:%d %s\n", __FILE__, __LINE__, #x ); exit( 1 ); } } while ( 0 )

/* ---- the rest of the engine */

static cvar_t maxclients, zero, fps, timeout, zombietime, reconnectlimit, running, empty;
cvar_t *cl_packetdelay = &zero, *cl_packetloss = &zero, *cl_paused = &zero, *cl_shownet = &zero;
cvar_t *com_cl_running = &running, *com_dedicated = &zero, *com_speeds = &zero, *com_sv_running = &running, *sv_paused = &zero;
int cvar_modifiedFlags, time_game;
qboolean com_errorEntered;

void QDECL Com_Error( int code, const char *fmt, ... ) { printf( "FAIL: Com_Error %s\n", fmt ); exit( 1 ); }
void QDECL Com_Printf( const char *fmt, ... ) {}
void QDECL Com_DPrintf( const char *fmt, ... ) {}
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
void Com_Memcpy( void *d, const void *s, const size_t c ) { memcpy( d, s, c ); }
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
int Com_HashKey( char *string, int maxlen ) { return 0; }
int Com_Milliseconds( void ) { return 0; }
void Com_BeginRedirect( char *buffer, int buffersize, void ( *flush )( char * ) ) {}
void Com_EndRedirect( void ) {}
char *CopyString( const char *in ) { return strdup( in ); }

static int zoneBlocks, files;
static void *Alloc( int size ) { zoneBlocks++; return calloc( 1, size ); }
void *Z_Malloc( int size ) { return Alloc( size ); }
static int zoneFull;
void *Z_TryTagMalloc( int size, int tag ) { return zoneFull ? NULL : Alloc( size ); }
void Z_Free( void *p ) { zoneBlocks--; free( p ); }

cvar_t *Cvar_Get( const char *name, const char *value, int flags ) { return &zero; }
void Cvar_Set( const char *name, const char *value ) {}
char *Cvar_VariableString( const char *name ) { return ""; }
float Cvar_VariableValue( const char *name ) { return 0; }
char *Cvar_InfoString( int bit ) { return ""; }
char *Cvar_InfoString_Big( int bit ) { return ""; }
qboolean Cvar_Command( void ) { return qfalse; }
void FS_FCloseFile( fileHandle_t f ) { files--; }
int FS_FileIsInPAK( const char *name, int *checksum ) { return -1; }
qboolean FS_idPak( char *pak, char *base ) { return qfalse; }
qboolean FS_VerifyPak( const char *pak ) { return qfalse; }
const char *FS_LoadedPakPureChecksums( void ) { return ""; }
char *FS_ShiftStr( const char *string, int shift ) { return ""; }
int FS_Read( void *buffer, int len, fileHandle_t f ) { return 0; }
int FS_SV_FOpenFileRead( const char *name, fileHandle_t *f ) { return 0; }
static int slept;
void NET_Sleep( int msec ) { slept += msec; }
qboolean Sys_IsLANAddress( netadr_t adr ) { return qfalse; }
int Sys_Milliseconds( void ) { return 0; }
qboolean Sys_StringToAdr( const char *s, netadr_t *a ) { return qfalse; }
void CL_Disconnect( qboolean showMainMenu ) {}
void CL_ForwardCommandToServer( const char *string ) {}
qboolean CL_GameCommand( void ) { return qfalse; }
qboolean UI_GameCommand( void ) { return qfalse; }
qboolean CM_AreasConnected( int a, int b ) { return qtrue; }
byte *CM_ClusterPVS( int cluster ) { return NULL; }
int CM_LeafArea( int leaf ) { return 0; }
int CM_LeafCluster( int leaf ) { return 0; }
int CM_PointLeafnum( const vec3_t p ) { return 0; }
int CM_WriteAreaBits( byte *buffer, int area ) { return 0; }
void SV_BotFrame( int time ) {}
void SV_BotFreeClient( int n ) {}
void SV_GameBinaryMessageReceived( int n, const char *buf, int len, int time ) {}
qboolean SV_GameCommand( void ) { return qfalse; }
qboolean SV_GameIsCoop( void ) { return qfalse; }
qboolean SV_GameIsSinglePlayer( void ) { return qfalse; }
void SV_Heartbeat_f( void ) {}
void SV_RemoveOperatorCommands( void ) {}
void SV_ShutdownGameProgs( void ) {}
static qboolean banned;
qboolean SV_TempBanIsBanned( netadr_t address ) { return banned; }
void *VM_ExplicitArgPtr( vm_t *vm, int value ) { return NULL; }
static svEntity_t svEntity;
svEntity_t *SV_SvEntityForGentity( sharedEntity_t *ent ) { return &svEntity; }
static sharedEntity_t entities[MAX_CLIENTS];
sharedEntity_t *SV_GentityNum( int n ) { return &entities[n]; }
static playerState_t playerState;
playerState_t *SV_GameClientNum( int n ) { return &playerState; }

static int packets, commands;
static char lastPacket[64];
void Sys_SendPacket( int length, const void *data, netadr_t to ) {
	packets++;
	memset( lastPacket, 0, sizeof( lastPacket ) );
	memcpy( lastPacket, data, length < 63 ? length : 63 );
}

static void ( *game )( int call, int client );
int QDECL VM_Call( vm_t *vm, int callNum, ... ) {
	va_list ap;
	int n;
	va_start( ap, callNum );
	n = va_arg( ap, int );
	va_end( ap );
	if ( game ) {
		game( callNum, n );
	}
	return 0;
}

/* ---- players */

#define CLIENTS 4
#define FRAGMENT_SIZE 1300    /* net_chan.c */
#define QPORT   0x1234

static void Start( void ) {
	svs.time = 100000;
	svs.clients = calloc( CLIENTS, sizeof( client_t ) );
	svs.numSnapshotEntities = 1024;
	svs.snapshotEntities = calloc( svs.numSnapshotEntities, sizeof( entityState_t ) );
}

static void Reset( void ) {
	int i;

	memset( svs.clients, 0, sizeof( client_t ) * CLIENTS );
	memset( entities, 0, sizeof( entities ) );
	memset( svs.challenges, 0, sizeof( svs.challenges ) );
	for ( i = 0; i < CLIENTS; i++ ) {
		client_t *cl = &svs.clients[i];
		netadr_t adr = { NA_IP, { 10, 0, 0, i + 1 } };
		adr.port = 27960;
		cl->state = CS_ACTIVE;
		cl->gentity = &entities[i];
		cl->rate = 25000;
		cl->lastPacketTime = svs.time;
		cl->deltaMessage = -1;
		Netchan_Setup( NS_SERVER, &cl->netchan, adr, QPORT );
	}
	for ( i = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		free( sv.configstrings[i] );
		sv.configstrings[i] = CopyString( "" );
	}
	/* a gamestate of several fragments */
	for ( i = 0; i < 40; i++ ) {
		char big[500];
		int k;
		for ( k = 0; k < (int)sizeof( big ) - 1; k++ ) {
			big[k] = 'A' + ( i * 7 + k * 13 ) % 50;
		}
		big[k] = 0;
		free( sv.configstrings[CS_PLAYERS + i] );
		sv.configstrings[CS_PLAYERS + i] = CopyString( big );
	}
	sv.state = SS_GAME;
	sv.serverId = sv.restartedServerId = 100;
	zoneBlocks = files = packets = commands = 0;
	game = NULL;
}

/* A client packet: header, then commands, "%i" in one becoming its number. */
static void Packet( client_t *cl, int serverId, int messageAcknowledge, const char *command, int count ) {
	static byte data[MAX_MSGLEN];
	msg_t msg;
	int i;

	MSG_Init( &msg, data, sizeof( data ) );
	MSG_Bitstream( &msg );
	MSG_WriteLong( &msg, serverId );
	MSG_WriteLong( &msg, messageAcknowledge );
	MSG_WriteLong( &msg, cl->reliableSequence );
	for ( i = 1; i <= count; i++ ) {
		MSG_WriteByte( &msg, clc_clientCommand );
		MSG_WriteLong( &msg, cl->lastClientCommand + i );
		MSG_WriteString( &msg, va( command, i ) );
	}
	MSG_WriteByte( &msg, clc_EOF );
	CHECK( !msg.overflowed );
	MSG_BeginReading( &msg );
	SV_ExecuteClientMessage( cl, &msg );
}

/* The sequence number of the last packet to an address, fragment bit and all. */
static int LastSequence( void ) {
	int sequence;
	memcpy( &sequence, lastPacket, sizeof( sequence ) );
	return LittleLong( sequence );
}

static int Queued( client_t *cl ) {
	netchan_buffer_t *b;
	int n = 0;
	for ( b = cl->netchan_start_queue; b; b = b->next ) {
		n++;
	}
	return n;
}

static void CountCommands( int call, int client ) {
	if ( call == GAME_CLIENT_COMMAND ) {
		commands++;
	}
}

/* ---- */

/* Every gamestate behind an unsent one waits in the zone, where running out is fatal. */
static void Queue( void ) {
	static byte large[3 * FRAGMENT_SIZE];
	client_t *cl = &svs.clients[1];
	int i;

	/* one packet of chained donedl */
	Reset();
	cl->state = CS_CONNECTED;
	Packet( cl, sv.serverId, 0, "donedl", 300 );
	CHECK( cl->state == CS_ZOMBIE && zoneBlocks == 0 );    /* before: 299 messages */

	/* an old serverId, with every gamestate claimed lost */
	Reset();
	cl->state = CS_CONNECTED;
	cl->gamestateMessageNum = -1;
	for ( i = 0; i < 300 && cl->state != CS_ZOMBIE; i++ ) {
		Packet( cl, 1, 0x7fffffff, "", 0 );
	}
	CHECK( i == 6 && cl->state == CS_ZOMBIE && zoneBlocks == 0 );

	/* the rest of the packet that gets it dropped does not reach the game */
	Reset();
	game = CountCommands;
	cl->state = CS_CONNECTED;
	for ( i = 0; i < 5; i++ ) {
		SV_SendClientGameState( cl );
	}
	CHECK( Queued( cl ) == 4 && cl->state == CS_PRIMED );
	Packet( cl, 1, 0x7fffffff, "say", 1 );
	CHECK( cl->state == CS_ZOMBIE && zoneBlocks == 0 && commands == 0 );

	/* nothing waits for a client that has been dropped */
	Reset();
	SV_SendClientGameState( cl );
	SV_DropClient( cl, "gone" );
	CHECK( cl->state == CS_ZOMBIE && cl->netchan.unsentFragments );
	for ( i = 0; i < 10; i++ ) {
		SV_SendClientSnapshot( cl );
	}
	CHECK( zoneBlocks == 0 && !cl->netchan_start_queue );

	/* with no zone left, the client is dropped and the game goes on */
	Reset();
	cl->state = CS_CONNECTED;
	zoneFull = 1;
	SV_SendClientGameState( cl );
	CHECK( cl->state == CS_PRIMED );
	SV_SendClientGameState( cl );
	CHECK( cl->state == CS_ZOMBIE && zoneBlocks == 0 );
	zoneFull = 0;

	/* a client in the game with a large message under way: the map change's two
	   snapshots go after it, whole, before the server goes on */
	Reset();
	svs.clients[2].state = svs.clients[3].state = CS_FREE;    /* so its packets are the last */
	Netchan_Transmit( &cl->netchan, 3 * FRAGMENT_SIZE, large );
	CHECK( cl->netchan.unsentFragments );
	SV_FinalCommand( "spawnserver", qfalse );
	CHECK( cl->state == CS_ACTIVE && !cl->netchan.unsentFragments && !cl->netchan_start_queue );    /* before: 2 queued */
	CHECK( cl->netchan.outgoingSequence == 4 && LastSequence() == 3 && zoneBlocks == 0 );

	/* a loading client: a gamestate behind a fragmented one, then the map
	   change's two messages, all sent before the server goes on, in order (it
	   acts on their commands only once it is in the game) */
	Reset();
	cl->state = CS_CONNECTED;
	svs.clients[2].state = svs.clients[3].state = CS_FREE;
	SV_SendClientGameState( cl );
	SV_SendClientGameState( cl );
	CHECK( cl->netchan.unsentFragments && Queued( cl ) == 1 );
	SV_FinalCommand( "spawnserver", qfalse );
	CHECK( cl->state == CS_PRIMED && !cl->netchan.unsentFragments && !cl->netchan_start_queue );    /* before: 3 queued */
	CHECK( cl->netchan.outgoingSequence == 5 && LastSequence() == 4 && zoneBlocks == 0 );

	/* nor is a client with a full queue dropped by the map change */
	Reset();
	cl->state = CS_CONNECTED;
	for ( i = 0; i < 5; i++ ) {
		SV_SendClientGameState( cl );
	}
	CHECK( Queued( cl ) == 4 );
	SV_FinalCommand( "spawnserver", qfalse );
	CHECK( cl->state == CS_PRIMED && !cl->netchan.unsentFragments && !cl->netchan_start_queue && zoneBlocks == 0 );    /* before: dropped */

	/* final messages large enough to go in fragments themselves go in full too */
	Reset();
	cl->state = CS_CONNECTED;
	for ( i = 0; i < 4; i++ ) {
		SV_SendServerCommand( cl, "print \"%0900i\"", i );
	}
	SV_FinalCommand( "spawnserver", qfalse );
	CHECK( !cl->netchan.unsentFragments && !cl->netchan_start_queue && cl->netchan.outgoingSequence == 3 );    /* before: fragments left */

	/* a local client is left to its frames: its loopback holds 16 packets */
	Reset();
	cl->netchan.remoteAddress.type = NA_LOOPBACK;
	cl->state = CS_CONNECTED;
	SV_SendClientGameState( cl );
	SV_SendClientGameState( cl );
	SV_FinalCommand( "spawnserver", qfalse );
	CHECK( cl->state == CS_PRIMED && cl->netchan.unsentFragments && Queued( cl ) == 3 );
	for ( i = 0; i < 100 && cl->netchan.unsentFragments; i++ ) {
		SV_Netchan_TransmitNextFragment( cl );
	}
	CHECK( i < 100 && !cl->netchan_start_queue && cl->netchan.outgoingSequence == 5 && zoneBlocks == 0 );

	/* with no message under way, nothing is sent and no sequence number used */
	Reset();
	SV_Netchan_TransmitNextFragment( cl );
	CHECK( packets == 0 && cl->netchan.outgoingSequence == 1 );    /* before: an empty fragment, and 2 */

	/* queueing sends a fragment: when that is the last one the queue is next,
	   or it would wait behind every later message */
	Reset();
	cl->state = CS_CONNECTED;
	SV_SendClientGameState( cl );
	while ( cl->netchan.unsentLength - cl->netchan.unsentFragmentStart >= FRAGMENT_SIZE ) {
		SV_Netchan_TransmitNextFragment( cl );
	}
	CHECK( cl->netchan.unsentFragments && cl->netchan.outgoingSequence == 1 );
	SV_SendClientGameState( cl );
	CHECK( cl->netchan.unsentFragments && cl->netchan.outgoingSequence == 2 && !cl->netchan_start_queue );
	puts( "server flood: queued messages bounded, in order and freed" );
}

static void Connect( client_t *cl, const char *userinfo ) {
	netadr_t from = cl->netchan.remoteAddress;

	svs.challenges[0].adr = from;
	svs.challenges[0].challenge = 1234;
	Cmd_TokenizeString( va( "connect \"\\protocol\\%i\\challenge\\1234\\qport\\%i%s\"", PROTOCOL_VERSION, QPORT, userinfo ) );
	SV_DirectConnect( from );
}

static void Download( client_t *cl ) {
	int i;

	SV_SendClientGameState( cl );
	SV_SendClientGameState( cl );
	cl->download = 5;
	files++;
	for ( i = 0; i < MAX_DOWNLOAD_WINDOW; i++ ) {
		cl->downloadBlocks[i] = Z_Malloc( MAX_DOWNLOAD_BLKSIZE );
	}
}

/* What a slot holds is released before the slot is overwritten. */
static void Slots( void ) {
	client_t *cl = &svs.clients[1];
	int i;

	Reset();
	for ( i = 0; i < 100; i++ ) {
		Download( cl );
		CHECK( files == 1 && zoneBlocks == 1 + MAX_DOWNLOAD_WINDOW );
		svs.time += 4000;
		Connect( cl, "\\name\\player" );
		CHECK( cl->state == CS_CONNECTED && files == 0 && zoneBlocks == 0 );
	}

	/* a slot that is free, but not yet empty */
	Reset();
	Download( cl );
	cl->state = CS_FREE;
	svs.time += 4000;
	Connect( cl, "\\name\\player" );
	CHECK( cl->state == CS_CONNECTED && files == 0 && zoneBlocks == 0 );

	Reset();
	Download( cl );
	Download( &svs.clients[2] );
	SV_Shutdown( "" );
	CHECK( files == 0 && zoneBlocks == -MAX_CONFIGSTRINGS );
	Start();
	puts( "server flood: downloads and queues freed with their slot" );
}

static int renames;
static void Rename( int call, int client ) {
	if ( call == GAME_CLIENT_USERINFO_CHANGED ) {
		renames++;
		SV_SendServerCommand( NULL, "print \"%s renamed\n\"", svs.clients[client].name );
	}
}

static qboolean Everyone( int state ) {
	int i;
	for ( i = 0; i < CLIENTS; i++ ) {
		if ( svs.clients[i].state != state ) {
			return qfalse;
		}
	}
	return qtrue;
}

/* Every new name is a command to every player, dropped at 257 not acknowledged. */
static void Userinfo( void ) {
	client_t *cl = &svs.clients[1];
	int i;

	Reset();
	game = Rename;
	renames = 0;
	for ( i = 0; i < 2; i++ ) {
		Packet( cl, sv.serverId, 0, "userinfo \"\\name\\player%i\"", 150 );
	}
	CHECK( Everyone( CS_ACTIVE ) && renames == 5 );    /* before: all dropped */
	CHECK( cl->lastClientCommand == 300 && !strcmp( cl->name, "player5" ) );
	/* the newest is not lost */
	SV_Frame( 900 );
	CHECK( renames == 5 );
	SV_Frame( 100 );
	CHECK( renames == 6 && !strcmp( cl->name, "player150" ) && strstr( cl->userinfo, "\\player150" ) );
	SV_Frame( 5000 );
	CHECK( renames == 6 );

	/* nor does it replace a newer one */
	Packet( cl, sv.serverId, 0, "userinfo \"\\name\\old%i\"", 6 );
	CHECK( renames == 11 && !strcmp( cl->name, "old5" ) );
	svs.time += 2000;
	Packet( cl, sv.serverId, 0, "userinfo \"\\name\\new\"", 1 );
	SV_Frame( 5000 );
	CHECK( renames == 12 && !strcmp( cl->name, "new" ) );

	/* nor reach whoever has the slot next */
	Packet( cl, sv.serverId, 0, "userinfo \"\\name\\gone%i\"", 10 );
	SV_DropClient( cl, "left" );
	cl->state = CS_ACTIVE;
	renames = 0;
	SV_Frame( 5000 );
	CHECK( renames == 0 );

	/* the host's own are not held */
	Reset();
	game = Rename;
	cl->netchan.remoteAddress.type = NA_LOOPBACK;
	Packet( cl, sv.serverId, 0, "userinfo \"\\name\\host%i\"", 20 );
	CHECK( renames == 20 );
	puts( "server flood: userinfo changes held to one a second" );
}

static void Broadcast( int call, int client ) {
	if ( call == GAME_CLIENT_COMMAND ) {
		commands++;
		SV_SendServerCommand( NULL, "print \"%s\n\"", Cmd_Argv( 0 ) );
	}
}

/* So is a command to the game that it answers with a message to everyone. */
static void Commands( void ) {
	client_t *cl = &svs.clients[1];
	int i, state;

	for ( state = CS_PRIMED; state <= CS_ACTIVE; state++ ) {
		Reset();
		game = Broadcast;
		cl->state = state;
		Packet( cl, sv.serverId, 0, "vote yes", 300 );
		CHECK( cl->state == state && svs.clients[0].state == CS_ACTIVE && commands == 20 );    /* before: all dropped */
		CHECK( cl->lastClientCommand == 300 );
	}
	svs.time += 200;
	Packet( cl, sv.serverId, 0, "vote yes", 100 );
	CHECK( commands == 24 );
	svs.time += 2000;
	Packet( cl, sv.serverId, 0, "vote yes", 100 );
	CHECK( commands == 44 );

	/* a busy player is never held: menus that send ten at once, then ten a second */
	Reset();
	game = CountCommands;
	for ( i = 0; i < 600; i++ ) {
		svs.time += 100;
		Packet( cl, sv.serverId, 0, "say hello", i % 50 ? 1 : 10 );
	}
	CHECK( commands == 600 + 12 * 9 );

	/* a download's own commands do not count */
	Reset();
	game = CountCommands;
	cl->state = CS_CONNECTED;
	Packet( cl, sv.serverId, 0, "nextdl %i", 300 );
	Packet( cl, sv.serverId, 0, "say hello", 1 );
	CHECK( commands == 1 );

	/* nor do the host's */
	Reset();
	game = CountCommands;
	cl->netchan.remoteAddress.type = NA_LOOPBACK;
	Packet( cl, sv.serverId, 0, "say hello", 100 );
	CHECK( commands == 100 );
	puts( "server flood: commands to the game held to 20 a second" );
}

static void Forged( const char *connect ) {
	netadr_t from = svs.clients[1].netchan.remoteAddress;
	int i;

	svs.time += 5000;
	packets = 0;
	for ( i = 0; i < 100; i++ ) {
		Cmd_TokenizeString( va( connect, PROTOCOL_VERSION ) );
		SV_DirectConnect( from );
	}
	CHECK( packets == 10 );    /* before: 100 */
	svs.time += 3000;          /* a real client's next try */
	SV_DirectConnect( from );
	CHECK( packets == 11 );
}

/* What answers a connect goes to its source, which may be forged until it names its challenge. */
static void Replies( void ) {
	client_t *cl = &svs.clients[1];
	int i;

	Reset();
	cl->state = CS_FREE;
	Forged( "connect \"\\protocol\\1\"" );
	Forged( "connect \"\\protocol\\%i\\challenge\\5\"" );
	banned = qtrue;
	Forged( "connect \"\\protocol\\%i\"" );
	banned = qfalse;

	/* one that has its challenge connects all the same */
	for ( i = 0; i < 100; i++ ) {
		Cmd_TokenizeString( "connect \"\\protocol\\1\"" );
		SV_DirectConnect( cl->netchan.remoteAddress );
	}
	packets = 0;
	Connect( cl, "\\name\\player" );
	CHECK( cl->state == CS_CONNECTED && packets == 1 );
	puts( "server flood: refusals to connect limited" );
}

/* A dedicated server waiting for a map gives the time to others; a client does not sleep. */
static void NoMap( void ) {
	cvar_t dedicated;

	Reset();
	slept = 0;
	running.integer = 0;
	SV_Frame( 50 );
	CHECK( slept == 0 );
	memset( &dedicated, 0, sizeof( dedicated ) );
	dedicated.integer = 1;
	com_dedicated = &dedicated;
	SV_Frame( 50 );
	CHECK( slept == 50 );    /* before: spun */
	com_dedicated = &zero;
	running.integer = 1;
	puts( "server flood: no map, no spin" );
}

int main( void ) {
	maxclients.integer = CLIENTS;
	fps.integer = 20;
	timeout.integer = 240;
	zombietime.integer = 2;
	reconnectlimit.integer = 3;
	running.integer = 1;
	empty.string = "";
	sv_maxclients = &maxclients;
	sv_fps = &fps;
	sv_timeout = &timeout;
	sv_zombietime = &zombietime;
	sv_reconnectlimit = &reconnectlimit;
	sv_privatePassword = sv_fullmsg = sv_tempbanmessage = &empty;
	sv_privateClients = sv_minPing = sv_maxPing = sv_killserver = sv_lanForceRate = sv_maxRate = sv_dl_maxRate = &zero;
	sv_pure = sv_floodProtect = sv_padPackets = sv_showAverageBPS = sv_onlyVisibleClients = sv_showloss = &zero;
	sv_packetloss = sv_packetdelay = &zero;
	Swap_Init();
	Netchan_Init( 0 );
	Start();
	Queue();
	Slots();
	Replies();
	Userinfo();
	Commands();
	NoMap();
	puts( "server flood: all passed" );
	return 0;
}
