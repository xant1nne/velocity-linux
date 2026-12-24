
// ================================================================================
// Эксклюзив от @imguisource_bot
// Канал: @ImGui_Source_FIXNEY (ImGui Source)
// Резерв: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once

#include <pch/platform.hpp>
#include <external/xdraw/xdraw.hpp>
#include <utilities/threadpool/threadpool.hpp>

namespace velocity::game {

	class icon_cache {
	public:
		struct icon {
			std::shared_ptr<xdraw::texture> texture;
			int width{ }, height{ };
		};
		const icon* get( const std::string& name, float scale );
		void clear( );

	private:
		enum class phase {
			loading,
			decoded,
			ready,
			failed
		};

		struct entry {
			icon result;
			std::vector<std::byte> svg;
			std::atomic<phase> progress{ phase::loading };
			threadpool::job job;
		};
		std::unordered_map<std::string, std::unique_ptr<entry>> entries_;
	};

	inline icon_cache equipment_icons;
} // namespace velocity::game
