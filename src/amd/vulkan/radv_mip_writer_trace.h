/* SPDX-License-Identifier: MIT */

#ifndef RADV_MIP_WRITER_TRACE_H
#define RADV_MIP_WRITER_TRACE_H

#ifdef __ANDROID__
#include <stdbool.h>
struct radv_cmd_buffer;
struct radv_graphics_state_key;
struct radv_shader_binary;

extern unsigned radv_mip_writer_trace_count;

void radv_mip_writer_trace_binary(unsigned id, const struct radv_shader_binary *binary,
                                  const struct radv_graphics_state_key *gfx_state, unsigned scoped_lowered);
void radv_mip_writer_trace_draw(struct radv_cmd_buffer *cmd_buffer, unsigned count, unsigned instances);
#endif

#endif
