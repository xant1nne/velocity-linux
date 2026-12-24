
// ================================================================================
// Бот с сурсами: @imguisource_bot
// Основной канал (ImGui Source): @ImGui_Source_FIXNEY
// Дополнительный канал (shit src 🧨): @il2cpp_src
// ================================================================================

#pragma once
#include <external/xdraw/vulkan_renderer.hpp>
#include <core/rendering/preview_visuals.hpp>
#include <array>
#include <vector>
namespace model_animation {
	struct actor;
	struct library;
} // namespace model_animation
namespace native_preview {
	struct preview_weapon;
	struct viewmodel_sequence;
	class animated_scene {
		struct implementation;
		std::unique_ptr<implementation> impl_;

	public:
		animated_scene( std::shared_ptr<const model_animation::actor>, std::shared_ptr<const model_animation::library>,
						std::shared_ptr<const preview_weapon> = { }, std::shared_ptr<const viewmodel_sequence> = { } );
		~animated_scene( );
		std::shared_ptr<xdraw::texture> texture( ) const;
		std::shared_ptr<xdraw::texture> glow_texture( ) const;
		void prepare( float seconds, bool idle_only = false, const visual_options& = { } );
		const std::array<float, 4>& bounds( ) const;
		const std::vector<std::array<float, 4>>& skeleton( ) const;
		void record( VkCommandBuffer );
	};
} // namespace native_preview
