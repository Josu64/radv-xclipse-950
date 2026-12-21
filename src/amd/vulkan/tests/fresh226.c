// SPDX-License-Identifier: MIT
#include "../radv_scope218.h"
#include <assert.h>

int main(void)
{
   int image, view, bo;
   struct radv_reload_key k = {&image, &view, &bo, 4096, 2};
   VkRenderingAttachmentInfo a[3] = {0};
   for (unsigned i = 0; i < 3; ++i)
      a[i].imageView = (VkImageView)(uintptr_t)(i + 1);
   VkRenderingInfo r = {.layerCount = 1, .colorAttachmentCount = 2, .pColorAttachments = a, .pDepthAttachment = a+2};
   assert(radv_fresh226(&r, 0, false, true, k));
   assert(!radv_fresh226(&r, 1, false, true, k));
   assert(!radv_fresh226(&r, 0, true, true, k));
   assert(!radv_fresh226(&r, 0, false, false, k));
   assert(!radv_fresh226(&r, 0, false, true, (struct radv_reload_key){0}));
   for (unsigned i = 0; i < 3; ++i) {
      a[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      assert(!radv_fresh226(&r, 0, false, true, k));
      a[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
   }
   a[0].imageView = VK_NULL_HANDLE;
   assert(!radv_fresh226(&r, 0, false, true, k));
   r.pDepthAttachment = NULL;
   assert(!radv_fresh226(&r, 0, false, true, k));
}
