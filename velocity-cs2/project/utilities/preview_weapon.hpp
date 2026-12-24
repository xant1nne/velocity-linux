
// ================================================================================
// Powered by @imguisource_bot | Channels: @ImGui_Source_FIXNEY, @il2cpp_src
// ================================================================================

#pragma once
#include <utilities/model_animation.hpp>
namespace native_preview {
	struct preview_weapon {
		std::string path;
		std::vector<model_thumbnail::part> parts;
		model_animation::rig skeleton;
		std::shared_ptr<const model_animation::menu_sequence> animation;
		int root{ -1 };
		preview_weapon( const std::filesystem::path& directory, const std::string& resource, bool lobby_animation = true )
			: path( resource ), parts( model_thumbnail::mesh( directory, resource ) ),
			  skeleton( model_animation::rig::model( parts.front( ).model_skeleton ) ),
			  animation( lobby_animation ? model_animation::weapon_sequence( directory, resource ) : nullptr )
		{
			for ( auto& p : parts )
			{
				p.model_skeleton = nullptr;
			}
			auto found = skeleton.lookup.find( "weapon" );
			if ( found != skeleton.lookup.end( ) )
			{
				root = int( found->second );
			}
		}
	};

	inline std::shared_ptr<const preview_weapon> shared_weapon( const std::filesystem::path& directory,
																						const std::string& path, bool lobby_animation = true )
	{
		struct entry {
			std::shared_ptr<const preview_weapon> weapon;
			uint64_t used{ };
			size_t bytes{ };
		};
		static std::mutex mutex;
		static std::unordered_map<std::string, entry> cache;
		static uint64_t clock{ };
		std::lock_guard lock( mutex );
		auto key = directory.generic_string( ) + "/" + path + ( lobby_animation ? "#lobby" : "#viewmodel" );
		auto found = cache.find( key );
		if ( found != cache.end( ) )
		{
			found->second.used = ++clock;
			return found->second.weapon;
		}
		auto weapon = std::make_shared<const preview_weapon>( directory, path, lobby_animation );
		size_t cost = 0;
		for ( const auto& p : weapon->parts )
		{
			cost += p.vertices.capacity( ) * sizeof( model_thumbnail::vertex ) +
					p.indices.capacity( ) * sizeof( uint32_t ) + p.color.rgba.capacity( ) + p.normal.rgba.capacity( ) +
					p.ao.rgba.capacity( ) + p.metalness.rgba.capacity( );
		}
		cache.emplace( key, entry{ weapon, ++clock, cost } );
		size_t bytes = 0;
		for ( const auto& [ k, e ] : cache )
		{
			bytes += e.bytes;
		}
		while ( cache.size( ) > 8 || ( bytes > 64 * 1024 * 1024 && cache.size( ) > 1 ) )
		{
			auto oldest = cache.end( );
			for ( auto i = cache.begin( ); i != cache.end( ); ++i )
			{
				if ( i->first != key && ( oldest == cache.end( ) || i->second.used < oldest->second.used ) )
				{
					oldest = i;
				}
			}
			if ( oldest == cache.end( ) )
			{
				break;
			}
			bytes -= oldest->second.bytes;
			cache.erase( oldest );
		}
		return weapon;
	}
} // namespace native_preview
