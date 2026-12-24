
// ================================================================================
// Package distributed via @imguisource_bot
// Channel ImGui Source: @ImGui_Source_FIXNEY
// Channel shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/features/changer/custom_agent.hpp>
#include <core/features/changer/agent_skeleton.hpp>
#include <utilities/custom_agents.hpp>
#include <utilities/model_animation.hpp>
#include <chrono>
#include <mutex>
#include <unordered_map>

namespace features::changer::custom_agent {
	validation check( const std::string& path, const std::string& reference )
	{
		struct entry { validation state{ validation::pending }; threadpool::job job; std::chrono::steady_clock::time_point retry{}; };
		struct cache { std::mutex mutex; std::unordered_map<std::string, entry> entries; };
		static auto* shared = new cache;
		if ( path.empty() || reference.empty() ) return validation::invalid;
		const auto key = path + '\n' + reference;
		std::lock_guard lock( shared->mutex );
		const auto now = std::chrono::steady_clock::now();
		auto [it, inserted] = shared->entries.try_emplace( key );
		auto& item = it->second;
		if ( !inserted && ( item.state != validation::invalid || now < item.retry ) ) return item.state;
		item.state = validation::pending;
		item.job = threadpool::run( [key, path, reference] {
			bool valid = false;
			try {
				const auto root = game_path::csgo_directory();
				if ( root && !custom_agents::is_arm_model( path ) && custom_agents::available( path ) ) {
					const auto model = model_animation::data( *root, path );
					const auto original = model_animation::data( *root, reference );
					const auto rig = model_animation::rig::model( model.at( "m_modelSkeleton" ) );
					const auto baseline = model_animation::rig::model( original.at( "m_modelSkeleton" ) );
					valid = agent_skeleton::compatible( rig.names, rig.parents, baseline.names, baseline.parents );
				}
			} catch ( ... ) { valid = false; }
			std::lock_guard guard( shared->mutex );
			auto& result = shared->entries.at( key );
			result.state = valid ? validation::valid : validation::invalid;
			result.retry = std::chrono::steady_clock::now() + std::chrono::seconds( 10 );
		}, threadpool::job_priority::low );
		if ( !item.job ) { item.state = validation::invalid; item.retry = now + std::chrono::seconds( 1 ); }
		return item.state;
	}
}
