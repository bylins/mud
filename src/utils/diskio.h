/**************************************************************************
*  File: diskio.h    		              	           Part of Bylins *
*  Usage: Fast file buffering  				                  *
*	                                                                  *
*  (C) Copyright 1998 by Brian Boyle                                      *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                       *
**************************************************************************/

#ifndef _DISKIO_H_
#define _DISKIO_H_

#define FB_READ        (1 << 0)    // read from disk       //
#define FB_WRITE    (1 << 1)    // write to disk        //
#define FB_APPEND    (1 << 2)    // write with append    //

#define FB_STARTSIZE    4192    // 4k starting buffer for writes //

/*#ifndef IS_SET
#define IS_SET(flag, bits)	((flag) & (bits))
#endif
*/

#include <cstdio>
#include <string>
#include "engine/core/sysdep.h"
#include "utils/printf_format.h"

namespace DiskIo {

bool read_line(FILE *fl, std::string &line, bool cut_cr_lf);

}
typedef struct {
	char *buf;        // start of buffer                      //
	char *ptr;        // current location pointer             //
	int size;        // size in bytes of buffer              //
	int flags;        // read/write/append, future expansion  //
	char *name;        // filename (for delayed writing)       //
	// Исходные байты файла, как они лежат на диске. buf может быть перекодирован в нативную
	// кодировку движка (issue #3681), а CRC файлов игроков считается по ИСХОДНОМУ содержимому,
	// иначе сумма разъедется. Под KOI8-R это тот же указатель, что и buf.
	char *raw;         // original on-disk bytes (for CRC)     //
	int raw_size;      // size of raw in bytes                 //
} FBFILE;

void ExtractTagFromArgument(char *argument, char *tag);
int fbgetline(FBFILE *fbfl, char *line);
FBFILE *fbopen(char *fname, int mode);
size_t fbclose(FBFILE *fbfl);
int fbprintf(FBFILE *fbfl, const char *format, ...) __attribute__((format(BYLINS_PRINTF_FORMAT, 2, 3)));
void fbrewind(FBFILE *fbfl);
int fbcat(char *fromfilename, FBFILE *tofile);
char *fbgetstring(FBFILE *fl);

#endif

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
