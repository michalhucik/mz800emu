/**
 * @file   open_folder.cpp
 * @brief  Otevření složky ve správci souborů systému (viz open_folder.h).
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#include <glib.h>
#include <SDL3/SDL.h>

#include "open_folder.h"


void open_folder_uri_decode_non_ascii(char *uri)
{
    if (!uri) return;
    char *out = uri;
    for (const char *in = uri; *in; in++) {
        if (in[0] == '%' && g_ascii_isxdigit(in[1]) && g_ascii_isxdigit(in[2])) {
            const int byte = (g_ascii_xdigit_value(in[1]) << 4) | g_ascii_xdigit_value(in[2]);
            if (byte >= 0x80) {
                *out++ = (char) byte;
                in += 2;
                continue;
            }
        }
        *out++ = *in;
    }
    *out = '\0';
}


char *open_folder_uri(const char *abs_path)
{
    if (!abs_path) return NULL;
    char *uri = g_filename_to_uri(abs_path, NULL, NULL);
#ifdef G_OS_WIN32
    open_folder_uri_decode_non_ascii(uri);
#endif
    return uri;
}


bool open_folder_in_file_manager(const char *abs_path)
{
    char *uri = open_folder_uri(abs_path);
    const bool ok = uri && SDL_OpenURL(uri);
    g_free(uri);
    return ok;
}
