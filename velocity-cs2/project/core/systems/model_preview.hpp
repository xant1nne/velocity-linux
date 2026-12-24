
// ================================================================================
// Official Telegram Bot: t.me/imguisource_bot
// Official Channels:
// 1. ImGui Source -> t.me/ImGui_Source_FIXNEY
// 2. shit src 🧨 -> t.me/il2cpp_src
// ================================================================================

#pragma once

#include <core/features/changer/econ_item_system.hpp>
#include <core/rendering/preview_visuals.hpp>
#include <memory>

namespace native_preview {

	struct image {
		std::shared_ptr<xdraw::texture> texture, glow_texture;
		int width{ }, height{ };
		std::array<float, 4> bounds{ };
		std::vector<std::array<float, 4>> skeleton;
	};

	class previews {
		struct state;
		std::unique_ptr<state> state_;

	public:
		previews( );
		~previews( );

		const image* request( const std::string& model );
		const image* inspect( const std::string& model, std::uint64_t session, std::string_view weapon = { }, const visual_options& = { } );
		const char* status( const std::string& model ) const;
		const char* inspection_status( const std::string& model ) const;

		void begin_frame( );
		void record( VkCommandBuffer );
		void clear( );

	private:
		const image* acquire( const std::string& model, bool inspection, std::string_view weapon = { } );
	};

	inline previews g_preview;
} // namespace native_preview
