/*
cl_update.c - BLACKLINE: asks the release page whether a newer build exists

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.
*/

#include "common.h"
#include "client.h"
#include "net_ws.h"
#include "platform/platform.h"

// The newest GitHub release carries latest.txt: its first line is the version (1.0.1), the
// next lines describe the zip for Update.bat (see scripts/release.ps1).
#define BL_UPDATE_URL		"https://github.com/EdwardAbiAad/blackline/releases/latest/download/latest.txt"
#define BL_VERSION_FILE		"version.txt"
#define BL_UPDATE_LAUNCHER	"Update.bat"

// read-only for the player: the menu reads them
static CVAR_DEFINE_AUTO( bl_version, "", FCVAR_READ_ONLY, "installed BLACKLINE version" );
static CVAR_DEFINE_AUTO( bl_update_version, "", FCVAR_READ_ONLY, "newer BLACKLINE version found by bl_update_check (empty: none)" );
static CVAR_DEFINE_AUTO( bl_update_url, "", FCVAR_PRIVILEGED, "testing, developer mode only: where bl_update_check looks for latest.txt" );

static qboolean bl_update_in_flight;

/*
==================
CL_ParseVersion

reads "1.2.3" from the start of a buffer that need not end in a zero (spaces and a
UTF-8 byte order mark in front are skipped). out gets the text, v the three numbers
==================
*/
static qboolean CL_ParseVersion( const byte *data, size_t size, char *out, size_t outsize, int v[3] )
{
	size_t i = 0, n = 0;
	int part = 0;
	qboolean digit = false;

	if( !data || outsize < 2 )
		return false;

	while( i < size && ( data[i] == ' ' || data[i] == '\t' || data[i] >= 0x80 ))
		i++;

	v[0] = v[1] = v[2] = 0;

	for( ; i < size && n < outsize - 1; i++ )
	{
		byte c = data[i];

		if( c >= '0' && c <= '9' )
		{
			if( v[part] > 99999 )
				return false;
			v[part] = v[part] * 10 + ( c - '0' );
			digit = true;
		}
		else if( c == '.' && digit && part < 2 )
		{
			part++;
			digit = false;
		}
		else break;

		out[n++] = (char)c;
	}
	out[n] = 0;

	// all three numbers, and nothing but the end of the line after them
	if( part != 2 || !digit )
		return false;
	if( i < size && data[i] != '\r' && data[i] != '\n' && data[i] != ' ' && data[i] != '\t' && data[i] != 0 )
		return false;

	return true;
}

static qboolean CL_LocalVersion( char *out, size_t outsize, int v[3] )
{
	fs_offset_t len = 0;
	byte *buf = FS_LoadFile( BL_VERSION_FILE, &len, true );
	qboolean ok;

	if( !buf )
		return false;

	ok = CL_ParseVersion( buf, (size_t)len, out, outsize, v );
	Mem_Free( buf );
	return ok;
}

static void CL_UpdateResponse( const char *url, qboolean success, const byte *data, size_t size, void *userdata )
{
	char remote[16], local[16];
	int rv[3], lv[3], i;

	bl_update_in_flight = false;

	// no network, no release yet, a broken file: stay silent, the player just sees no Update button
	if( !success || !data || size == 0 )
	{
		Con_Reportf( "bl_update_check: no answer from %s\n", url );
		return;
	}

	if( !CL_ParseVersion( data, size, remote, sizeof( remote ), rv ))
	{
		Con_Reportf( "bl_update_check: %s does not start with a version number\n", url );
		return;
	}

	if( !CL_LocalVersion( local, sizeof( local ), lv ))
		return;

	for( i = 0; i < 3; i++ )
	{
		if( rv[i] != lv[i] )
			break;
	}

	if( i < 3 && rv[i] > lv[i] )
	{
		Con_Printf( "BLACKLINE %s is available (installed: %s)\n", remote, local );
		Cvar_FullSet( bl_update_version.name, remote, FCVAR_READ_ONLY );
	}
	else
	{
		Con_Reportf( "bl_update_check: up to date (installed %s, latest %s)\n", local, remote );
		Cvar_FullSet( bl_update_version.name, "", FCVAR_READ_ONLY );
	}
}

/*
==================
CL_UpdateCheck_f

bl_update_check: the answer arrives later in bl_update_version
==================
*/
static void CL_UpdateCheck_f( void )
{
	const char *url = BL_UPDATE_URL;

	if( bl_update_in_flight )
		return;

	if( host_developer.value && bl_update_url.string[0] )
		url = bl_update_url.string;

	NET_Config( true, false ); // open the sockets: the menu asks before any game has started

	if( HTTP_GetToMemory( url, CL_UpdateResponse, NULL ))
		bl_update_in_flight = true;
}

/*
==================
CL_UpdateInstall_f

bl_update_install: starts Update.bat from the game's folder (the engine's working
directory) and quits, because a running game cannot replace its own files
==================
*/
static void CL_UpdateInstall_f( void )
{
	if( !bl_update_version.string[0] )
	{
		Con_Printf( "bl_update_install: no newer version known (run bl_update_check first)\n" );
		return;
	}

	if( !FS_SysFileExists( BL_UPDATE_LAUNCHER ))
	{
		Con_Printf( S_ERROR "bl_update_install: %s is missing from the game folder\n", BL_UPDATE_LAUNCHER );
		return;
	}

	Platform_ShellExecute( BL_UPDATE_LAUNCHER, NULL );
	Sys_Quit( __func__ );
}

void CL_InitUpdate( void )
{
	char local[16];
	int lv[3];

	Cvar_RegisterVariable( &bl_version );
	Cvar_RegisterVariable( &bl_update_version );
	Cvar_RegisterVariable( &bl_update_url );

	if( CL_LocalVersion( local, sizeof( local ), lv ))
		Cvar_FullSet( bl_version.name, local, FCVAR_READ_ONLY );

	Cmd_AddRestrictedCommand( "bl_update_check", CL_UpdateCheck_f, "ask the release page whether a newer BLACKLINE exists" );
	Cmd_AddRestrictedCommand( "bl_update_install", CL_UpdateInstall_f, "close the game and install the newer BLACKLINE" );
}
