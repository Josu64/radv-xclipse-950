// SPDX-License-Identifier: MIT
#include "../radv_scope218.h"
#include <assert.h>

int
main(void)
{
   int image, view, bo;
   struct radv_reload_key k = {&image, &view, &bo, 4096, 128};
   assert(!radv_scope218(k, false, 8, true).bit);
   assert(!radv_scope218(k, true, 1, true).bit);
   assert(!radv_scope218(k, true, 8, false).bit);
   k = radv_scope218(k, true, 8, true);
   for (unsigned i = 0; i < 8; i++) {
      assert(radv_bind218(k, i == 1 ? 6 : 7, i == 2 ? NULL : &image, i == 3 ? NULL : &view,
                          i == 4 ? NULL : &bo, i == 5 ? 4097 : 4096,
                          i == 6 ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL) == (i == 0 || i == 7));
   }
}
