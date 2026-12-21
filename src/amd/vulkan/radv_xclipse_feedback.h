/* SPDX-License-Identifier: MIT */
/* Track prior writes to sampled R32 attachments in GENERAL layout. */
static struct radv_choice139
radv_139_select(struct radv_cmd_state *s)
{
   struct radv_rendering_state *r = &s->render;
   const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   unsigned bound = 0;
   for (unsigned i = 0; i < r->color_att_count; ++i) {
      const struct radv_attachment *a = &r->color_att[i];
      const struct radv_image_view *v = a->iview;
      if (v && v == r->history139.views[i] && a->layout == VK_IMAGE_LAYOUT_GENERAL &&
          a->format == VK_FORMAT_R32_SFLOAT && v->vk.format == VK_FORMAT_R32_SFLOAT &&
          v->image->vk.format == VK_FORMAT_R32_SFLOAT && v->image->vk.samples == VK_SAMPLE_COUNT_1_BIT &&
          (v->image->vk.usage & usage) == usage)
         bound |= 1u << i;
   }
   const struct radv_dynamic_state *d = &s->dynamic;
   return radv_139_step(&r->history139, bound, d->color_write_mask, d->color_write_enable, s->cb_shader_mask,
                        d->vk.rs.rasterizer_discard_enable, d->feedback_loop_aspects & VK_IMAGE_ASPECT_COLOR_BIT);
}
