// SPDX-License-Identifier: MIT
#pragma once
#include "radv_reload72.h"

/* Latch once, independently of later writer cancellation. Changing encoding
 * midway through rendering would require another representation transition. */
static inline struct radv_reload_key
radv_scope218(struct radv_reload_key k, bool expanded, unsigned colors, bool depth)
{
   if (colors > 1 && depth && k.bit && k.image && k.view && k.bo && k.address &&
       expanded)
      return k;
   return (struct radv_reload_key){0};
}

static inline bool
radv_bind218(struct radv_reload_key k, unsigned slot, const void *image, const void *view,
             const void *bo, uint64_t address, VkImageLayout layout)
{
   return slot < 8 && k.bit == (1u << slot) && layout == VK_IMAGE_LAYOUT_GENERAL &&
          k.image == image && k.view == view && k.bo == bo && k.address == address;
}

/* Called before meta work can advance the rendering count.
 * A fresh transition can protect this rendering, never arm a writer exit. */
static inline bool
radv_fresh226(const VkRenderingInfo *info, unsigned prior, bool matched, bool supported,
              struct radv_reload_key key)
{
   if (prior || matched || !supported || !key.bit || !key.image || !key.view || !key.bo || !key.address ||
       !radv_reload_scope(info) || info->colorAttachmentCount < 2 || !info->pDepthAttachment ||
       !info->pDepthAttachment->imageView || info->pDepthAttachment->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR ||
       (info->pStencilAttachment && info->pStencilAttachment->imageView &&
        info->pStencilAttachment->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR))
      return false;

   unsigned active = 0;
   for (unsigned i = 0; i < info->colorAttachmentCount; i++) {
      const VkRenderingAttachmentInfo *a = &info->pColorAttachments[i];
      if (!a->imageView)
         continue;
      if (a->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR)
         return false;
      active++;
   }
   return active > 1;
}
