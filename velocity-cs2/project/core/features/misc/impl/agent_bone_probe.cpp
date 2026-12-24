
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#ifdef VELOCITY_DEVELOPMENT
#include <core/features/misc/agent_bone_probe.hpp>
#include <utilities/atomic_snapshot.hpp>
#include <utilities/game_path.hpp>
#include <utilities/model_animation.hpp>
#include <utilities/threadpool/threadpool.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace velocity::game {
	namespace {
		struct result { std::array<char, 256> path{}; agent_bone_indices indices{}; bool valid{}; };
		atomic_snapshot<result> published;
		std::atomic<bool> pending{};
	}
	std::optional<agent_bone_indices> resolve_agent_bone_indices( const std::vector<std::string>& names )
	{
		if ( names.empty() || names.size() > 4096 ) return {};
		agent_bone_indices indices{ static_cast<std::uint32_t>(names.size()), 0, 0 };
		unsigned hands{}, weapons{};
		for ( std::size_t i = 0; i < names.size(); ++i ) {
			const auto name = model_animation::canonical( names[i] );
			if ( name == "hand_r" ) { indices.hand = i; ++hands; }
			if ( name == "wpn" ) { indices.weapon = i; ++weapons; }
		}
		return hands == 1 && weapons == 1 ? std::optional{indices} : std::nullopt;
	}
	std::optional<agent_bone_indices> probe_agent_bones( const std::string& path )
	{
		if ( path.empty() || path.size() >= 256 || path.find("..") != std::string::npos ||
			 !( path.starts_with("agents/models/") || path.starts_with("characters/models/") ) || !path.ends_with(".vmdl") ) return {};
		if ( const auto known = published.read(); known && path == known->path.data() )
			return known->valid ? std::optional{known->indices} : std::nullopt;
		bool expected = false;
		if ( !pending.compare_exchange_strong( expected, true, std::memory_order_acq_rel ) ) return {};
		const auto job = threadpool::run( [path] {
			result out{};
			std::memcpy( out.path.data(), path.data(), path.size() );
			try {
				const auto root = game_path::csgo_directory();
				if ( root ) {
					const auto model = model_animation::data( *root, path );
					const auto rig = model_animation::rig::model( model.at("m_modelSkeleton") );
					if ( const auto indices = resolve_agent_bone_indices( rig.names ) ) { out.indices = *indices; out.valid = true; }
				}
			} catch ( ... ) { }
			published.publish( out );
			pending.store( false, std::memory_order_release );
		}, threadpool::job_priority::low );
		if ( !job ) pending.store( false, std::memory_order_release );
		return {};
	}
}
#endif
