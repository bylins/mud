/**************************************************************************
*  File: diskio.cpp    		              	           Part of Bylins *
*  Usage: Fast file buffering  				                  *
*	                                                                  *
*  (C) Copyright 1998 by Brian Boyle                                      *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                       *
**************************************************************************/

#include <sys/stat.h>
#include <string>
#include <cstring>
#include "utils/native_text.h"
#include "utils/saved_file.h"
#include "engine/core/sysdep.h"
#include "utils/utils.h"
#include "diskio.h"

// комментарий на русском в надежде починить кодировки bitbucket

int fbgetline(FBFILE *fbfl, char *line) {
	if (!fbfl || !line || !*fbfl->ptr)
		return false;

	char *r = fbfl->ptr, *w = line;

	for (; *r && (*r != '\n') && (r <= (fbfl->buf + fbfl->size)); r++)
		*(w++) = *r;

	while (*r == '\r' || *r == '\n')
		r++;

	*w = '\0';

	if (r > fbfl->buf + fbfl->size)
		return false;
	else {
		fbfl->ptr = r;
		return true;
	}
}

int find_string_size(char *str) {
	int i;
	char *p;

	if (!str || !*str || *str == '~')
		return 0;

	for (i = 1, p = str; *p; i++) {
		switch (*p) {
			case '\r': i++;
				if (*(++p) == '\n')
					p++;
				break;
			case '\n': i++;
				if (*(++p) == '\r') {
					*(p - 1) = '\r';
					*(p++) = '\n';
				}
				break;
			case '~':
				if (*(p - 1) == '\r' || *(p - 1) == '\n' ||
					*(p + 1) == '\r' || *(p + 1) == '\n' || *(p + 1) == '\0')
					return i;
				else
					p++;
				break;
			default: p++;
		}
	}
	return i;
}

char *fbgetstring(FBFILE *fl) {
	int size;
	char *str, *r, *w;

	if (!fl || !*fl->ptr)
		return nullptr;

	if (!(size = find_string_size(fl->ptr)))
		return nullptr;

	str = (char *) malloc(size + 1);
	*str = '\0';
	r = fl->ptr;
	w = str;

	for (; *r; r++, w++) {
		switch (*r) {
			case '\r': *(w++) = '\r';
				*w = '\n';
				if (*(r + 1) == '\n')
					r++;
				break;
			case '\n': *(w++) = '\r';
				*w = '\n';
				break;
			case '~':
				if (*(r - 1) == '\r' || *(r - 1) == '\n' ||
					*(r + 1) == '\r' || *(r + 1) == '\n' || *(r + 1) == '\0') {
					*w = '\0';
					for (r++; *r == '\r' || *r == '\n'; r++);
					fl->ptr = r;
					return str;
				} else
					*w = *r;
				break;
			case '\0': *w = '\0';
				fl->ptr = r;
				return str;
			default: *w = *r;
		}
	}
	fl->ptr = r;
	return str;
}

FBFILE *fbopen_for_read(char *fname) {
	int err;
	FILE *fl;
	struct stat sb;
	FBFILE *fbfl;

	if (!(fbfl = (FBFILE *) malloc(sizeof(FBFILE))))
		return nullptr;

	if (!(fl = fopen(fname, "r"))) {
		free(fbfl);
		return nullptr;
	}

	err = fstat(fileno(fl), &sb);
	if (err < 0 || sb.st_size <= 0) {
		free(fbfl);
		fclose(fl);
		return nullptr;
	}

	fbfl->size = sb.st_size;

	CREATE(fbfl->buf, fbfl->size + 1);
	CREATE(fbfl->name, fbfl->size + 1);

	fbfl->ptr = fbfl->buf;
	fbfl->flags = FB_READ;
	strcpy(fbfl->name, fname);

	auto dummy = fread(fbfl->buf, sizeof(char), fbfl->size, fl);
	fbfl->raw = fbfl->buf;
	fbfl->raw_size = fbfl->size;

	// Данные на диске лежат в KOI8-R. Поднимаем весь буфер до нативной кодировки движка здесь,
	// где размер под нашим контролем -- построчная конверсия рисковала бы переполнить буфер
	// вызывающего, ведь кириллица при перекодировке удлиняется. Исходные байты остаются в raw
	// для CRC.
	{
		const std::string native = native_text::from_disk_line(fbfl->buf);
		if (native.size() != static_cast<size_t>(fbfl->size)) {
			char *converted = nullptr;
			CREATE(converted, native.size() + 1);
			memcpy(converted, native.c_str(), native.size() + 1);
			fbfl->buf = converted;
			fbfl->size = static_cast<int>(native.size());
			fbfl->ptr = fbfl->buf;
		}
	}
	UNUSED_ARG(dummy);

	fclose(fl);

	return fbfl;
}

FBFILE *fbopen_for_write(char *fname, int mode) {
	FBFILE *fbfl;

	if (!(fbfl = (FBFILE *) malloc(sizeof(FBFILE))))
		return nullptr;

	if (!(fbfl->buf = (char *) malloc(FB_STARTSIZE))) {
		free(fbfl);
		return nullptr;
	}
	if (!(fbfl->name = (char *) malloc(strlen(fname) + 1))) {
		free(fbfl->buf);
		free(fbfl);
		return nullptr;
	}
	strcpy(fbfl->name, fname);
	fbfl->ptr = fbfl->buf;
	fbfl->size = FB_STARTSIZE;
	fbfl->flags = mode;

	return fbfl;
}

FBFILE *fbopen(char *fname, int mode) {
	if (!fname || !*fname || !mode)
		return nullptr;

	if (IS_SET(mode, FB_READ))
		return fbopen_for_read(fname);
	else if (IS_SET(mode, FB_WRITE) || IS_SET(mode, FB_APPEND))
		return fbopen_for_write(fname, mode);
	else
		return nullptr;
}

size_t fbclose_for_read(FBFILE *fbfl) {
	if (!fbfl) {
		return 0;
	}

	// buf мог быть перекодирован в отдельный буфер; raw при этом указывает на исходный.
	if (fbfl->raw && fbfl->raw != fbfl->buf) {
		free(fbfl->raw);
	}
	if (fbfl->buf) {
		free(fbfl->buf);
	}
	if (fbfl->name) {
		free(fbfl->name);
	}
	free(fbfl);
	return 1;
}

size_t fbclose_for_write(FBFILE *fbfl) {
	const char *arg;
	FILE *fl;

	if (!fbfl || !fbfl->name || fbfl->ptr == fbfl->buf) {
		return 0;
	}

	if (IS_SET(fbfl->flags, FB_APPEND)) {
		arg = "wa";
	} else {
		arg = "w";
	}

	size_t len = strlen(fbfl->buf);
	if (0 == len) {
		return 0;
	}
	std::string tname_str = std::string(fbfl->name) + ".tmp";
	const char* tname = tname_str.c_str();

	if (!(fl = fopen(tname, arg))) {
		return 0;
	}

	const size_t bytes_written = fwrite(fbfl->buf, sizeof(char), len, fl);
	const int close_status = fclose(fl);
	const bool complete = bytes_written == len && close_status == 0;
	if (!complete) {
		log("SYSERR: cannot write or close '%s'", tname);
		remove(tname);
	}
	const bool saved = complete && utils::ReplaceSavedFile(tname, fbfl->name);
	free(fbfl->name);
	free(fbfl->buf);
	free(fbfl);

	return saved ? bytes_written : 0;
}

size_t fbclose(FBFILE *fbfl) {
	if (fbfl) {
		if (IS_SET(fbfl->flags, FB_READ)) {
			return fbclose_for_read(fbfl);
		} else if (IS_SET(fbfl->flags, FB_WRITE | FB_APPEND)) {
			return fbclose_for_write(fbfl);
		}
	}
	return 0;
}

int fbprintf(FBFILE *fbfl, const char *format, ...) {
	va_list args;
	va_list measure;

	va_start(args, format);
	va_copy(measure, args);
	const int bytes_needed = vsnprintf(nullptr, 0, format, measure);
	va_end(measure);
	if (bytes_needed < 0) {
		va_end(args);
		return bytes_needed;
	}

	const size_t length = static_cast<size_t>(fbfl->ptr - fbfl->buf);
	const size_t required = length + static_cast<size_t>(bytes_needed) + 1;
	if (required > static_cast<size_t>(fbfl->size)) {
		size_t new_size = static_cast<size_t>(fbfl->size);
		while (new_size < required) {
			new_size += FB_STARTSIZE;
		}
		char *buffer = static_cast<char *>(realloc(fbfl->buf, new_size));
		if (!buffer) {
			va_end(args);
			return 0;
		}
		fbfl->buf = buffer;
		fbfl->ptr = fbfl->buf + length;
		fbfl->size = static_cast<int>(new_size);
	}

	const int bytes_written = vsnprintf(fbfl->ptr, static_cast<size_t>(fbfl->size) - length, format, args);
	va_end(args);
	if (bytes_written < 0) {
		return bytes_written;
	}

	fbfl->ptr += bytes_written;
	return bytes_written;
}

void fbrewind(FBFILE *fbfl) {
	fbfl->ptr = fbfl->buf;
}

int fbcat(char *fromfilename, FBFILE *tofile) {
	struct stat sb;
	FILE *fromfile;
	char *in_buf = 0;
	int errnum = 0, length = 0;

	if (!fromfilename || !*fromfilename || !tofile)
		return 0;

	if (!(fromfile = fopen(fromfilename, "r+b")))
		return 0;

	errnum = fstat(fileno(fromfile), &sb);
	if (errnum < 0 || sb.st_size <= 0)
		return 0;

	length = tofile->ptr - tofile->buf;
	tofile->buf = (char *) realloc(tofile->buf, tofile->size + sb.st_size);
	tofile->ptr = tofile->buf + length;
	tofile->size += sb.st_size;
	in_buf = (char *) malloc(sb.st_size + 1);
	in_buf[0] = 0;

	size_t amount = fread(in_buf, sb.st_size, 1, fromfile);
	UNUSED_ARG(amount);

	fbprintf(tofile, "%s", in_buf);
	fclose(fromfile);
	free(in_buf);
	return 1;
}

//////////////////////////////////////////////////////////////////////////////

namespace DiskIo {
using std::string;

const int read_line_blocksize = 1024;

bool read_line(FILE *fl, string &line, bool cut_cr_lf) {
	char buf[read_line_blocksize];

	line.erase();
	bool is_first = true;
	while (fgets(buf, sizeof buf, fl)) {
		is_first = false;
		line.append(buf);
		string::size_type sz = line.size();
		if (sz > 0 && line[sz - 1] != '\n')
			continue;
		break;
	}
	if (is_first)
		return false;

	if (cut_cr_lf) {
		string::size_type at = line.find_last_not_of("\r\n");
		if (at == string::npos)
			line.erase();
		else
			line.erase(at + 1);
	}
	return true;
}

///////////////////////////////////////////////////////////////////////////////

}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
