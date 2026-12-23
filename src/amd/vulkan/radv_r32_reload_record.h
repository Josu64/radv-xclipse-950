// SPDX-License-Identifier: MIT
// Android. Included after the rendering attachment helpers.
static struct radv_reload_key
radv_reload_candidate(struct radv_cmd_buffer *cb, const VkRenderingInfo *info, bool msrtss)
{
   const struct radv_device *device = radv_cmd_buffer_device(cb);
   const struct radv_reload_key none = {0};
   struct radv_reload_key candidate = {0};

   if (radv_device_physical(device)->info.xclipse_model != AC_XCLIPSE_950 || cb->qf != RADV_QUEUE_GENERAL ||
       cb->vk.level != VK_COMMAND_BUFFER_LEVEL_PRIMARY || cb->state.cond_render.type != -1 ||
       cb->state.cond_render.suspended || cb->gang.cs || vk_command_buffer_has_error(&cb->vk) || msrtss ||
       !radv_reload_scope(info) || (cb->vk.render_pass && cb->vk.render_pass->subpass_count != 1))
      return none;

   for (unsigned i = 0; i < info->colorAttachmentCount; i++) {
      const VkRenderingAttachmentInfo *att = &info->pColorAttachments[i];
      VK_FROM_HANDLE(radv_image_view, view, att->imageView);
      if (!view)
         continue;
      if (att->resolveMode || get_rendering_attachment_flags(info, att) ||
          get_image_layout(att) == VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT)
         return none;

      struct radv_image *image = view->image;
      if (view->vk.format != VK_FORMAT_R32_SFLOAT && image->vk.format != VK_FORMAT_R32_SFLOAT)
         continue;
      if (candidate.image || view->vk.format != VK_FORMAT_R32_SFLOAT || image->vk.format != VK_FORMAT_R32_SFLOAT ||
          view->vk.view_type != VK_IMAGE_VIEW_TYPE_2D || view->vk.aspects != VK_IMAGE_ASPECT_COLOR_BIT ||
          view->vk.base_mip_level || view->vk.base_array_layer || view->vk.level_count != 1 ||
          view->vk.layer_count != 1 || view->disable_dcc_mrt || image->vk.image_type != VK_IMAGE_TYPE_2D ||
          image->vk.mip_levels != 1 || image->vk.array_layers != 1 || image->vk.samples != VK_SAMPLE_COUNT_1_BIT ||
          image->vk.tiling != VK_IMAGE_TILING_OPTIMAL || image->vk.external_handle_types || !image->exclusive ||
          image->vk.sharing_mode != VK_SHARING_MODE_EXCLUSIVE || image->dcc_pred_offset || !image->bindings[0].bo ||
          !image->bindings[0].addr || attachment_initial_layout(att) != VK_IMAGE_LAYOUT_GENERAL ||
          !radv_reload_target(att, info->renderArea.extent, image->vk.extent, image->vk.create_flags,
                              image->vk.usage) ||
          !radv_layout_dcc_compressed(device, image, 0, VK_IMAGE_LAYOUT_GENERAL,
                                      radv_image_queue_family_mask(image, cb->qf)))
         return none;
      candidate = (struct radv_reload_key){image, view, image->bindings[0].bo, image->bindings[0].addr, 1u << i};
   }
   if (!candidate.image)
      return none;

   const VkRenderingAttachmentInfo *ds[] = {info->pDepthAttachment, info->pStencilAttachment};
   for (unsigned i = 0; i < 2; i++) {
      if (ds[i] && ds[i]->imageView &&
          (ds[i]->resolveMode || get_rendering_attachment_flags(info, ds[i]) ||
           get_image_layout(ds[i]) == VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT))
         return none;
   }
   return candidate;
}

/* The previous pass is over. We are inside begin's ordinary meta save/restore
 * scope, before client framebuffer setup. The only admitted intervening copy
 * uses compute on the graphics queue. Finish its reads before rewriting DCC. */
static bool
radv_reload_expand(struct radv_cmd_buffer *cb, struct radv_image_view *view)
{
   assert(cb->state.meta.inside_meta_op && !cb->state.render.active);
   struct radv_image *image = view->image;
   const VkImageSubresourceRange range = vk_image_view_subresource_range(&view->vk);

   const uint64_t color = AC_BARRIER_SYNC_AND_INV_CB | AC_BARRIER_SYNC_AND_INV_CB_META;
   const uint64_t before = color | AC_BARRIER_SYNC_CS;
   const uint64_t after = color | AC_BARRIER_INV_VMEM | AC_BARRIER_INV_L2_METADATA;
   cb->state.rb_clean = false;
   radv_stage_flush(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
   cb->state.flush_bits |= before | radv_src_access_flush(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, 0, image, &range);
   radv_emit_cache_flush(cb, false);

   bool ready = (cb->state.last_flush_bits & before) == before && !cb->state.flush_bits;
   const uint32_t *stream = cb->cs->b->buf;
   const unsigned start = cb->cs->b->cdw;
   cb->expansion_target = image;
   cb->expansion_recorded = false;
   radv_decompress_dcc(cb, image, &range);
   cb->expansion_target = NULL;
   ready &= stream == cb->cs->b->buf && cb->cs->b->cdw > start;

   cb->state.rb_clean = false;
   cb->state.flush_bits |=
      after | radv_dst_access_flush(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                                       VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                    0, image, &range);
   radv_emit_cache_flush(cb, false);
   return ready && cb->expansion_recorded && !vk_command_buffer_has_error(&cb->vk) &&
          (cb->state.last_flush_bits & after) == after && !cb->state.flush_bits && !cb->state.render.active &&
          cb->state.meta.inside_meta_op && (cb->state.meta.flags & RADV_META_SAVE_GRAPHICS_PIPELINE);
}

static bool
radv_pair_attachment_valid(const VkRenderingInfo *info, const struct radv_attachment *att, unsigned slot)
{
   const VkRenderingAttachmentInfo *a = &info->pColorAttachments[slot];
   const struct radv_image *im = att[slot].iview->image;
   return attachment_initial_layout(a) == VK_IMAGE_LAYOUT_GENERAL && att[slot].layout == VK_IMAGE_LAYOUT_GENERAL &&
          radv_reload_target(a, info->renderArea.extent, im->vk.extent, im->vk.create_flags, im->vk.usage);
}

static bool
radv_pair_eligible(struct radv_cmd_buffer *cb, const VkRenderingInfo *info, const struct radv_attachment *att,
                   struct radv_color_pair pair)
{
   const struct radv_image_view *v = att[pair.first].iview;
   if (!v || v != att[pair.second].iview || v->disable_dcc_mrt || v->vk.format != pair.format ||
       v->vk.view_type != VK_IMAGE_VIEW_TYPE_2D || v->vk.aspects != VK_IMAGE_ASPECT_COLOR_BIT || v->vk.base_mip_level ||
       v->vk.base_array_layer || v->vk.level_count != 1 || v->vk.layer_count != 1)
      return false;

   /* Layout and load/store state belong to each attachment even for identical views. */
   if (!radv_pair_attachment_valid(info, att, pair.first) || !radv_pair_attachment_valid(info, att, pair.second))
      return false;

   const struct radv_image *im = v->image;
   if (im->vk.format != VK_FORMAT_R8G8B8A8_UNORM || !(im->vk.create_flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) ||
       im->vk.image_type != VK_IMAGE_TYPE_2D || im->vk.mip_levels != 1 || im->vk.array_layers != 1 ||
       im->vk.samples != VK_SAMPLE_COUNT_1_BIT || im->vk.tiling != VK_IMAGE_TILING_OPTIMAL ||
       im->vk.external_handle_types || !im->exclusive || im->dcc_pred_offset || !im->bindings[0].bo ||
       !im->bindings[0].addr ||
       !radv_layout_dcc_compressed(radv_cmd_buffer_device(cb), im, 0, VK_IMAGE_LAYOUT_GENERAL,
                                   radv_image_queue_family_mask(im, cb->qf)))
      return false;

   for (unsigned j = 0; j < info->colorAttachmentCount; j++)
      if (att[j].iview && !radv_pair_contains(pair, j) && att[j].iview->image->bindings[0].addr == im->bindings[0].addr)
         return false;

   return true;
}

/* Expanding only R32 leaves stale reads through the mutable color views.
 * The observed case binds each view twice. Keep the exact slot pattern
 * and expand both formats before rendering so later binds can keep DCC off.
 */
static bool
radv_expand_mutable_pairs(struct radv_cmd_buffer *cb, const VkRenderingInfo *info, const struct radv_attachment *att)
{
   if (cb->r32_reload.key.bit != (1u << 7) || info->colorAttachmentCount != 8 || !info->pDepthAttachment ||
       !info->pDepthAttachment->imageView || cb->expansion_target || vk_command_buffer_has_error(&cb->vk))
      return false;

   /* Finish all validation before either expansion can emit commands. */
   if (!radv_pair_eligible(cb, info, att, radv_srgb_pair) || !radv_pair_eligible(cb, info, att, radv_unorm_pair))
      return false;

   return radv_reload_expand(cb, att[radv_srgb_pair.first].iview) &&
          radv_reload_expand(cb, att[radv_unorm_pair.first].iview);
}
