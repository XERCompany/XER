/*
 * Version macros.
 *
 * This file is part of FFmpeg (XER build).
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AVXERSOCKET_VERSION_H
#define AVXERSOCKET_VERSION_H

/**
 * @file
 * libavxersocket version macros
 */

#include "libavutil/version.h"

#include "version_major.h"

#define LIBAVXERSOCKET_VERSION_MINOR   0
#define LIBAVXERSOCKET_VERSION_MICRO 100

#define LIBAVXERSOCKET_VERSION_INT  AV_VERSION_INT(LIBAVXERSOCKET_VERSION_MAJOR, \
                                                  LIBAVXERSOCKET_VERSION_MINOR, \
                                                  LIBAVXERSOCKET_VERSION_MICRO)
#define LIBAVXERSOCKET_VERSION      AV_VERSION(LIBAVXERSOCKET_VERSION_MAJOR, \
                                              LIBAVXERSOCKET_VERSION_MINOR, \
                                              LIBAVXERSOCKET_VERSION_MICRO)
#define LIBAVXERSOCKET_BUILD        LIBAVXERSOCKET_VERSION_INT

#define LIBAVXERSOCKET_IDENT        "LavXs" AV_STRINGIFY(LIBAVXERSOCKET_VERSION)

#endif /* AVXERSOCKET_VERSION_H */
