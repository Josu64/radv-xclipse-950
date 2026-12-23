// SPDX-License-Identifier: MIT
// One potential producer per recording, never per image.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>

struct radv_reload_key {
   const void *image, *view, *bo;
   uint64_t address;
   unsigned bit;
};

struct radv_r32_reload {
   struct radv_reload_key key;
   bool wrote, pending;
   const void *stream;
   unsigned end;
};

static inline bool
radv_reload_scope(const VkRenderingInfo *info)
{
   return !(info->flags & ~VK_RENDERING_LOCAL_READ_CONCURRENT_ACCESS_CONTROL_BIT_KHR) && info->layerCount == 1 &&
          !info->viewMask && !info->renderArea.offset.x && !info->renderArea.offset.y && info->colorAttachmentCount &&
          info->colorAttachmentCount <= 8;
}

static inline bool
radv_reload_target(const VkRenderingAttachmentInfo *att, VkExtent2D area, VkExtent3D extent, uint64_t flags,
                   uint64_t usage)
{
   const uint64_t required = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   const uint64_t allowed = required | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
   return att->imageLayout == VK_IMAGE_LAYOUT_GENERAL && att->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD &&
          att->storeOp == VK_ATTACHMENT_STORE_OP_STORE && att->resolveMode == VK_RESOLVE_MODE_NONE &&
          area.width == extent.width && area.height == extent.height && extent.depth == 1 &&
          !(flags & ~(uint64_t)VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) && (usage & required) == required &&
          !(usage & ~allowed);
}

static inline void
radv_reload_forget(struct radv_r32_reload *s)
{
   *s = (struct radv_r32_reload){0};
}

/* Reject unaccounted command stream work. Advance only across checked
 * dependencies and image-to-buffer reads. Command chunk changes can miss
 * a match but must never allow an unobserved producer. */
static inline bool
radv_reload_contiguous(struct radv_r32_reload *s, const void *stream, unsigned pos)
{
   if (s->pending && (s->stream != stream || s->end != pos))
      radv_reload_forget(s);
   return s->pending;
}

static inline void
radv_reload_mark(struct radv_r32_reload *s, const void *stream, unsigned pos)
{
   if (s->pending) {
      s->stream = stream;
      s->end = pos;
   }
}

static inline void
radv_reload_transition(struct radv_r32_reload *s, const void *image, VkImageLayout src, VkImageLayout dst,
                       unsigned src_family, unsigned dst_family)
{
   if (s->pending && s->key.image == image &&
       (src != VK_IMAGE_LAYOUT_GENERAL || dst != src || src_family != dst_family))
      radv_reload_forget(s);
}

static inline bool
radv_reload_copy(struct radv_r32_reload *s, const void *stream, unsigned pos, const void *image, VkImageLayout layout,
                 const void *dest_bo)
{
   if (!radv_reload_contiguous(s, stream, pos))
      return false;
   if (!dest_bo || dest_bo == s->key.bo || (image == s->key.image && layout != VK_IMAGE_LAYOUT_GENERAL))
      radv_reload_forget(s);
   return s->pending && s->key.image == image;
}

static inline bool
radv_reload_begin(struct radv_r32_reload *s, struct radv_reload_key next, const void *stream, unsigned pos)
{
   bool match = radv_reload_contiguous(s, stream, pos) && next.bit && next.image && next.view && next.bo &&
                next.address && next.image == s->key.image && next.view == s->key.view && next.bo == s->key.bo &&
                next.address == s->key.address;
   *s = (struct radv_r32_reload){.key = next};
   return match;
}

static inline void
radv_reload_draw(struct radv_r32_reload *s, unsigned writes, bool feedback, bool supported)
{
   if (!s->key.image || s->pending)
      return;
   if (!supported || feedback)
      radv_reload_forget(s);
   else
      s->wrote |= (writes & s->key.bit) != 0;
}

static inline void
radv_reload_end(struct radv_r32_reload *s, const void *stream, unsigned pos)
{
   if (!s->wrote || s->pending) {
      radv_reload_forget(s);
      return;
   }
   s->pending = true;
   radv_reload_mark(s, stream, pos);
}
