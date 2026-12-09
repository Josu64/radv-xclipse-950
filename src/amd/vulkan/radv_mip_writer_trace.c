/* SPDX-License-Identifier: MIT */

#ifdef __ANDROID__
#include <android/log.h>
#include <inttypes.h>

#include "radv_cmd_buffer.h"
#include "radv_mip_writer_trace.h"
#include "radv_shader.h"
#include "sid.h"
#include "util/simple_mtx.h"
#include "util/u_atomic.h"

unsigned radv_mip_writer_trace_count;

static simple_mtx_t trace_lock = SIMPLE_MTX_INITIALIZER;
static struct {
   unsigned id;
   blake3_hash hash;
} binaries[32];

/* Keep separate room for the R16 and RGBA8 paths. */
static struct {
   unsigned count;
   bool truncated;
   uint64_t keys[24][10];
} seen_draws[2];

void
radv_mip_writer_trace_binary(unsigned id, const struct radv_shader_binary *binary,
                             const struct radv_graphics_state_key *gfx_state, unsigned scoped_lowered)
{
   blake3_hash hash;
   /* Use the same content identity as radv_shader_create_uncached. In-memory
    * reuse, a cache import and GPL linking can lead to different objects. */
   _mesa_blake3_compute(binary, binary->total_size, hash);

   simple_mtx_lock(&trace_lock);
   unsigned count = p_atomic_read(&radv_mip_writer_trace_count);
   assert(count < ARRAY_SIZE(binaries));
   binaries[count].id = id;
   memcpy(binaries[count].hash, hash, sizeof(hash));
   p_atomic_set(&radv_mip_writer_trace_count, count + 1);
   simple_mtx_unlock(&trace_lock);

   char formatted[BLAKE3_HEX_LEN];
   _mesa_blake3_format(formatted, hash);
   __android_log_print(ANDROID_LOG_INFO, "ZFlip7MipWriter",
                       "compile=%u fragment_binary=%s lib_flags=0x%x epilog=%u colors_needed=0x%x scoped_lowered=%u",
                       id, formatted, gfx_state ? gfx_state->lib_flags : 0,
                       gfx_state ? gfx_state->ps.color_outputs_need_epilog : 0,
                       gfx_state ? gfx_state->ps.epilog.colors_needed : 0, scoped_lowered);
}

static const uint32_t *
writer_descriptor(struct radv_cmd_buffer *cmd_buffer, uint32_t sampler_offset)
{
   const struct radv_descriptor_state *state = radv_get_descriptors_state(cmd_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS);
   if (!(state->valid & BITFIELD_BIT(0)) || !state->sets[0])
      return NULL;

   const struct radv_descriptor_set_header *set = &state->sets[0]->header;
   const struct radv_descriptor_set_layout *layout = set->layout;
   if (!set->mapped_ptr || !layout || layout->binding_count <= 257 ||
       layout->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT)
      return NULL;

   const struct radv_descriptor_set_binding_layout *binding = &layout->binding[257];
   const uint32_t required = sampler_offset + RADV_SAMPLER_DESC_SIZE;
   if (binding->type != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER || binding->array_size != 1 ||
       binding->has_ycbcr_sampler || binding->size < required ||
       binding->offset % sizeof(uint32_t) || binding->offset > set->size ||
       set->size - binding->offset < required)
      return NULL;

   return set->mapped_ptr + binding->offset / sizeof(uint32_t);
}

static bool
remember_draw(unsigned bucket, const uint64_t key[10])
{
   for (unsigned i = 0; i < seen_draws[bucket].count; i++) {
      if (!memcmp(seen_draws[bucket].keys[i], key, sizeof(seen_draws[bucket].keys[i])))
         return false;
   }

   if (seen_draws[bucket].count == ARRAY_SIZE(seen_draws[bucket].keys)) {
      if (!seen_draws[bucket].truncated)
         __android_log_print(ANDROID_LOG_INFO, "ZFlip7MipWriter", "draw_limit bucket=%u", bucket);
      seen_draws[bucket].truncated = true;
      return false;
   }

   memcpy(seen_draws[bucket].keys[seen_draws[bucket].count++], key, sizeof(seen_draws[bucket].keys[0]));
   return true;
}

void
radv_mip_writer_trace_draw(struct radv_cmd_buffer *cmd_buffer, unsigned count, unsigned instances)
{
   const struct radv_cmd_state *state = &cmd_buffer->state;
   const struct radv_rendering_state *render = &state->render;
   const struct radv_shader *ps = state->shaders[MESA_SHADER_FRAGMENT];
   const struct radv_graphics_pipeline *pipeline = state->graphics_pipeline;
   if (!pipeline || !ps || !render->active || !render->color_att_count)
      return;

   const struct radv_attachment *attachment = &render->color_att[0];
   if (!attachment->iview || (attachment->format != VK_FORMAT_R16_UNORM &&
                              attachment->format != VK_FORMAT_R8G8B8A8_UNORM))
      return;

   simple_mtx_lock(&trace_lock);
   unsigned compiles = 0;
   for (unsigned i = 0; i < p_atomic_read(&radv_mip_writer_trace_count); i++) {
      if (!memcmp(ps->hash, binaries[i].hash, sizeof(ps->hash)))
         compiles |= BITFIELD_BIT(binaries[i].id - 1);
   }
   simple_mtx_unlock(&trace_lock);
   if (!compiles)
      return;

   const char *enabled = getenv("RADV_XCLIPSE_MIP_WRITER_TRACE");
   if (!enabled || strcmp(enabled, "1"))
      return;

   const struct radv_physical_device *pdev = radv_device_physical(radv_cmd_buffer_device(cmd_buffer));
   const uint32_t sampler_offset = radv_get_combined_image_sampler_offset(pdev);
   const uint32_t *desc = writer_descriptor(cmd_buffer, sampler_offset);
   const uint32_t empty[8] = {0};
   const uint32_t *image = desc ? desc : empty;
   const uint32_t *sampler = desc ? desc + sampler_offset / sizeof(*desc) : empty;
   const uint32_t *c0 = attachment->iview->descriptor.plane0_descriptor;
   const uint32_t image_format = G_00A004_FORMAT_GFX10(image[1]);
   const uint32_t address_hi = G_00A004_BASE_ADDRESS_HI(image[1]);
   const bool same_base = desc && (image[0] || address_hi) && image[0] == c0[0] &&
                          address_hi == G_00A004_BASE_ADDRESS_HI(c0[1]);
   const unsigned dst_mip = attachment->iview->vk.base_mip_level;
   const unsigned min_lod = G_00A014_MIN_LOD_LO_GFX11(image[5]) | G_00A018_MIN_LOD_HI(image[6]) << 5;
   const unsigned bucket = attachment->format == VK_FORMAT_R16_UNORM ? 0 : 1;
   const uint64_t key[10] = {
      (uintptr_t)pipeline, compiles, dst_mip, same_base, image_format, image[3], image[4], min_lod,
      (uint64_t)sampler[0] << 32 | sampler[1], (uint64_t)sampler[2] << 32 | sampler[3],
   };

   simple_mtx_lock(&trace_lock);
   const bool first = remember_draw(bucket, key);
   simple_mtx_unlock(&trace_lock);
   if (!first)
      return;

   char fragment[BLAKE3_HEX_LEN];
   _mesa_blake3_format(fragment, ps->hash);
   __android_log_print(ANDROID_LOG_INFO, "ZFlip7MipWriter",
                       "draw fragment_binary=%s compile_bits=0x%x pipeline=%p pipeline_hash=%016" PRIx64
                       " flags=0x%" PRIx64 " fast_link=%u import_binary=%u "
                       "attachment=%u extent=%ux%u dst_mip=%u dst_layer=%u "
                       "count=%u instances=%u export=0x%x write_mask=0x%x epilog=%u binding=0:257 "
                       "descriptor=%u same_base=%u image_format=%u image3=%08x image4=%08x image_min_lod=%u "
                       "sampler=%08x_%08x_%08x_%08x",
                       fragment, compiles, (const void *)pipeline, pipeline->base.pipeline_hash,
                       pipeline->base.create_flags, pipeline->mip_writer_fast_link, pipeline->has_pipeline_binaries,
                       attachment->format, attachment->iview->extent.width,
                       attachment->iview->extent.height, dst_mip, attachment->iview->vk.base_array_layer,
                       count, instances, state->spi_shader_col_format, state->cb_shader_mask,
                       state->ps_epilog != NULL, desc != NULL, same_base, image_format, image[3], image[4],
                       min_lod, sampler[0], sampler[1], sampler[2], sampler[3]);
}
#endif
