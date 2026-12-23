// SPDX-License-Identifier: MIT
#pragma once
#include "radv_r32_reload.h"

/* Mutable color entry and framebuffer binds must cover the same slots. */
struct radv_color_pair {
   unsigned first, second;
   VkFormat format;
};

static const struct radv_color_pair radv_srgb_pair = {1, 2, VK_FORMAT_R8G8B8A8_SRGB};
static const struct radv_color_pair radv_unorm_pair = {3, 4, VK_FORMAT_R8G8B8A8_UNORM};

static inline bool
radv_pair_contains(struct radv_color_pair pair, unsigned slot)
{
   return slot == pair.first || slot == pair.second;
}

/* Latch once, independently of later writer cancellation. Changing encoding
 * midway through rendering would require another representation transition. */
static inline struct radv_reload_key
radv_r32_scope(struct radv_reload_key k, bool expanded, unsigned colors, bool depth)
{
   if (colors > 1 && depth && k.bit && k.image && k.view && k.bo && k.address && expanded)
      return k;
   return (struct radv_reload_key){0};
}

static inline bool
radv_matches_expanded_r32(struct radv_reload_key k, unsigned slot, const void *image, const void *view, const void *bo,
                          uint64_t address, VkImageLayout layout)
{
   return slot < 8 && k.bit == (1u << slot) && layout == VK_IMAGE_LAYOUT_GENERAL && k.image == image &&
          k.view == view && k.bo == bo && k.address == address;
}

/* Fresh entry needs multiple live colors. Reload already matched its
 * producer and only needs the clear veto for writer tracking. */
static inline bool
radv_entry_clean(const VkRenderingInfo *info, unsigned min_colors)
{
   const VkRenderingAttachmentInfo *ds[] = {info->pDepthAttachment, info->pStencilAttachment};
   for (unsigned i = 0; i < 2; i++) {
      if (ds[i] && ds[i]->imageView && ds[i]->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR)
         return false;
   }

   unsigned active = 0;
   for (unsigned i = 0; i < info->colorAttachmentCount; i++) {
      const VkRenderingAttachmentInfo *a = &info->pColorAttachments[i];
      if (!a->imageView)
         continue;
      if (a->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR)
         return false;
      active++;
   }
   return active >= min_colors;
}

/* Called before meta work can advance the rendering count.
 * A fresh transition can protect this rendering, never arm a writer exit. */
static inline bool
radv_is_fresh_r32_entry(const VkRenderingInfo *info, unsigned prior, bool matched, bool supported,
                        struct radv_reload_key key)
{
   if (prior || matched || !supported || !key.bit || !key.image || !key.view || !key.bo || !key.address ||
       !radv_reload_scope(info) || info->colorAttachmentCount < 2 || !info->pDepthAttachment ||
       !info->pDepthAttachment->imageView)
      return false;

   return radv_entry_clean(info, 2);
}
