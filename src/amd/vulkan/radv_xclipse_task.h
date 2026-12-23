/* SPDX-License-Identifier: MIT */
#ifndef RADV_XCLIPSE_TASK_H
#define RADV_XCLIPSE_TASK_H

/* A strip has length L, unit U and span S=floor(1023/U). For k>=2
 * tiles, volume >= (k-1)*S*U + U >= k*512: S*U >= 512 and
 * (S+1)*U >= 1024. If k=1 the whole grid fits (axis chosen from
 * the largest fitting prefix). Hence <= 2^22 / 512 tiles. */
#define RADV_X950_TASK_CAPACITY 1023u
#define RADV_X950_TASK_TILES 8192u
#define RADV_X950_TILE_BYTES 48u
#define RADV_X950_TILE_ACTIVE 44u

#endif
