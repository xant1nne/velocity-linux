#pragma once

#include <external/xdraw/vulkan_renderer.hpp>
#include <cstdint>
#include <memory>

namespace features::changer {

	struct panorama_preview_frame {
		std::shared_ptr<xdraw::texture> texture{ };
		int width{ };
		int height{ };
		float uv_x{ 1.0f };
		float uv_y{ 1.0f };
	};

	class panorama_preview {
	public:
		bool initialize( );
		void request( std::int16_t def_index, int paint_kit_id, int seed, float wear );
		void set_rotation( float yaw_deg, float pitch_deg );
		void close( );
		[[nodiscard]] panorama_preview_frame get_frame( );
		[[nodiscard]] VkImage active_image( ) const;
		[[nodiscard]] const char* status_text( ) const;
		void reset_render_resources( );
	};

	inline panorama_preview g_panorama_preview{ };

} // namespace features::changer
