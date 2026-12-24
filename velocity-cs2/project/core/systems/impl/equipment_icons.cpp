
// ================================================================================
// [TG] @imguisource_bot -> @ImGui_Source_FIXNEY (ImGui Source) -> @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/equipment_icons.hpp>
#include <utilities/game_path.hpp>
#include <utilities/model_thumbnail.hpp>
#include <external/xdraw/vulkan_renderer.hpp>

namespace velocity::game {
	void icon_cache::clear( )
	{
		for ( auto& [ key, value ] : entries_ )
		{
			if ( value->job )
			{
				value->job.wait( );
			}
		}

		xdraw::wait_renderer_idle( );
		entries_.clear( );
	}

	const icon_cache::icon* icon_cache::get( const std::string& name, float scale )
	{
		if ( name.empty( ) || name.size( ) > 64 ||
			 name.find_first_not_of( "abcdefghijklmnopqrstuvwxyz0123456789_" ) != std::string::npos || scale <= 0 ||
			 scale > 4 )
		{
			return nullptr;
		}

		const auto key = name + ":" + std::to_string( scale );
		auto found = entries_.find( key );
		if ( found == entries_.end( ) )
		{
			if ( entries_.size( ) >= 128 )
			{
				return nullptr;
			}

			auto root = game_path::csgo_directory( );
			if ( !root )
			{
				return nullptr;
			}

			found = entries_.emplace( key, std::make_unique<entry>( ) ).first;
			auto* target = found->second.get( );

			try
			{
				target->job = threadpool::run( [ target, root = std::move( *root ), name ] {
					try
					{
						auto raw = model_thumbnail::file( root, "panorama/images/icons/equipment/" + name + ".vsvg_c" );
						for ( const auto& block : model_thumbnail::blocks( raw ) )
						{
							if ( block.tag != "DATA" )
							{
								continue;
							}

							std::string_view text( reinterpret_cast<const char*>( block.data.data( ) ),
												   block.data.size( ) );
							const auto begin = text.find( "<svg" );
							const auto end = text.rfind( "</svg>" );
							if ( begin != text.npos && end != text.npos && end > begin )
							{
								const auto svg = std::as_bytes( block.data.subspan( begin, end + 6 - begin ) );
								target->svg.assign( svg.begin( ), svg.end( ) );
								break;
							}
						}
					}
					catch ( ... )
					{
					}
					target->progress.store( target->svg.empty( ) ? phase::failed : phase::decoded, std::memory_order_release );
				} );
			}
			catch ( ... )
			{
			}

			if ( !target->job )
			{
				target->progress.store( phase::failed, std::memory_order_release );
			}
		}

		auto& value = *found->second;
		if ( value.progress.load( std::memory_order_acquire ) == phase::decoded )
		{
			value.result.texture = xdraw::load_svg( value.svg, scale, &value.result.width, &value.result.height );
			value.svg = { };
			value.progress.store( value.result.texture ? phase::ready : phase::failed, std::memory_order_release );
		}

		return value.progress.load( std::memory_order_acquire ) == phase::ready ? &value.result : nullptr;
	}
} // namespace velocity::game
