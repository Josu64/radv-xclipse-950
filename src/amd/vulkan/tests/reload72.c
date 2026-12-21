// SPDX-License-Identifier: MIT
// Standalone host test. Uses the same pass history and write masks as the ICD.
#include "../radv_reload72.h"
#include "../radv_feedback139.h"
#include <assert.h>
#include <stdio.h>

static int image, view, bo, stream, other;
static const struct radv_reload_key source = {&image, &view, &bo, 4096, 1};
static const struct radv_reload_key dest = {&image, &view, &bo, 4096, 128};

static struct radv_reload72
producer(void)
{
   struct radv_reload72 s = {0};
   assert(!radv_reload_begin(&s, source, &stream, 0));
   radv_reload_draw(&s, 1, false, true);
   radv_reload_end(&s, &stream, 10);
   assert(s.pending);
   return s;
}

static void
test_recording(void)
{
   struct radv_reload72 s = producer();
   radv_reload_transition(&s, &image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, 0, 0);
   assert(radv_reload_copy(&s, &stream, 10, &image, VK_IMAGE_LAYOUT_GENERAL, &other));
   radv_reload_mark(&s, &stream, 30);
   assert(radv_reload_begin(&s, dest, &stream, 30));
   assert(!s.pending && !s.wrote);
   radv_reload_draw(&s, 128, true, true);
   radv_reload_end(&s, &stream, 40);
   assert(!radv_reload_begin(&s, dest, &stream, 40));

   // A consumer without feedback can become a fresh producer.
   radv_reload_draw(&s, 128, false, true);
   radv_reload_end(&s, &stream, 60);
   assert(radv_reload_begin(&s, source, &stream, 60));
   radv_reload_end(&s, &stream, 70);
   assert(!s.pending);

   for (unsigned i = 0; i < 12; i++) {
      s = producer();
      struct radv_reload_key k = dest;
      switch (i) {
      case 0: k.image = &other; break;
      case 1: k.view = &other; break;
      case 2: k.bo = &other; break;
      case 3: k.address++; break;
      case 4: radv_reload_forget(&s); break;
      case 5: radv_reload_transition(&s, &image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, 0, 1); break;
      case 6: radv_reload_transition(&s, &image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 0); break;
      case 7: assert(!radv_reload_copy(&s, &stream, 10, &image, VK_IMAGE_LAYOUT_GENERAL, &bo)); break;
      case 8: assert(!radv_reload_copy(&s, &stream, 10, &image, VK_IMAGE_LAYOUT_UNDEFINED, &other)); break;
      case 9: assert(!radv_reload_contiguous(&s, &stream, 11)); break;
      case 10: assert(!radv_reload_contiguous(&s, &other, 10)); break;
      case 11: k = (struct radv_reload_key){0}; break;
      }
      assert(!radv_reload_begin(&s, k, &stream, 10));
      assert(!radv_reload_begin(&s, dest, &stream, 10));
   }

   for (unsigned i = 0; i < 8; i++) {
      struct radv_history139 h = {0};
      radv_139_bind(&h, 0, &view, i != 0);
      struct radv_choice139 c = radv_139_step(&h, 1, i != 1, i != 2, i != 3, i == 4, false);
      radv_reload_forget(&s);
      assert(!radv_reload_begin(&s, source, &stream, 1));
      radv_reload_draw(&s, c.writes, false, i != 5);
      if (i == 6)
         radv_reload_draw(&s, 0, true, true);
      radv_reload_end(&s, &stream, 10);
      assert(radv_reload_begin(&s, dest, &stream, 10) == (i == 7));
   }
}

static void
test_scope(void)
{
   VkRenderingInfo info = {.colorAttachmentCount = 4, .layerCount = 1};
   VkRenderingAttachmentInfo att = {.imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
   const VkExtent2D area = {640, 360};
   const VkExtent3D extent = {640, 360, 1};
   const uint64_t usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
   assert(radv_reload_scope(&info));
   info.flags = VK_RENDERING_LOCAL_READ_CONCURRENT_ACCESS_CONTROL_BIT_KHR;
   assert(radv_reload_scope(&info));
   info.flags |= VK_RENDERING_RESUMING_BIT;
   assert(!radv_reload_scope(&info));
   info.flags = VK_RENDERING_SUSPENDING_BIT;
   assert(!radv_reload_scope(&info));
   info.flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
   assert(!radv_reload_scope(&info));
   info.flags = 0;
   info.viewMask = 1;
   assert(!radv_reload_scope(&info));
   info.viewMask = 0;
   info.layerCount = 2;
   assert(!radv_reload_scope(&info));
   assert(radv_reload_target(&att, area, extent, 0, usage));
   assert(radv_reload_target(&att, area, extent, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, usage | 3));
   assert(!radv_reload_target(&att, area, extent, 0, usage | VK_IMAGE_USAGE_STORAGE_BIT));
   assert(!radv_reload_target(&att, area, extent, 0, usage | VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT));
   assert(!radv_reload_target(&att, area, extent, VK_IMAGE_CREATE_ALIAS_BIT, usage));
   assert(!radv_reload_target(&att, area, extent, VK_IMAGE_CREATE_SPARSE_BINDING_BIT, usage));
   assert(!radv_reload_target(&att, (VkExtent2D){300, 360}, extent, 0, usage));
   att.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT;
   assert(!radv_reload_target(&att, area, extent, 0, usage));
   att.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
   att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   assert(!radv_reload_target(&att, area, extent, 0, usage));
   att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
   att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   assert(!radv_reload_target(&att, area, extent, 0, usage));
   att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
   assert(!radv_reload_target(&att, area, extent, 0, usage));
}

int
main(void)
{
   test_scope();
   test_recording();
   puts("reload72 scope, transitions, copy, write masks, identity, consumption and reuse passed");
   return 0;
}
