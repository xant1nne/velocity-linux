
// ================================================================================
// [METADATA]
// BOT=https://t.me/imguisource_bot
// MAIN_CHANNEL=https://t.me/ImGui_Source_FIXNEY
// EXTRA_CHANNEL=https://t.me/il2cpp_src
// ================================================================================

#include <core/systems/model_preview.hpp>
#include <core/systems/preview_cache.hpp>
#include <utilities/game_path.hpp>
#include <utilities/model_animation.hpp>
#include <core/systems/animated_scene.hpp>
#include <utilities/preview_weapon.hpp>
#include <utilities/viewmodel_sequence.hpp>
#include <utilities/threadpool/threadpool.hpp>
#include <atomic>

namespace native_preview {
	namespace {
		enum class phase {
			loading,
			ready,
			uploaded,
			failed
		};

		struct entry {
			image result;
			model_thumbnail::bytes pixels;
			std::atomic<phase> progress{ phase::loading };
			threadpool::job job;
			std::uint64_t touched{ }, session{ }, started{ };
			bool inspection{ }, requested{ };
			std::shared_ptr<const model_animation::library> assets;
			std::shared_ptr<const model_animation::actor> actor;
			std::unique_ptr<animated_scene> scene;
			std::shared_ptr<const preview_weapon> weapon;
			std::shared_ptr<const viewmodel_sequence> viewmodel;
		};

		model_thumbnail::bytes antialias( model_thumbnail::bytes source, unsigned w, unsigned h )
		{
			model_thumbnail::bytes result( size_t( w ) * h * 4 );
			for ( unsigned y = 0; y < h; y++ )
			{
				for ( unsigned x = 0; x < w; x++ )
				{
					unsigned alpha = 0, rgb[ 3 ]{ };
					for ( unsigned dy = 0; dy < 2; dy++ )
					{
						for ( unsigned dx = 0; dx < 2; dx++ )
						{
							auto p = source.data( ) + ( ( size_t( y * 2 + dy ) * w * 2 ) + x * 2 + dx ) * 4;
							alpha += p[ 3 ];
							for ( int c = 0; c < 3; c++ )
							{
								rgb[ c ] += unsigned( p[ c ] ) * p[ 3 ];
							}
						}
					}
					auto p = result.data( ) + ( size_t( y ) * w + x ) * 4;
					p[ 3 ] = ( alpha + 2 ) / 4;
					for ( int c = 0; c < 3; c++ )
					{
						p[ c ] = alpha ? ( rgb[ c ] + alpha / 2 ) / alpha : 0;
					}
				}
			}
			return result;
		}
	} // namespace

	struct previews::state {
		std::unordered_map<std::string, std::shared_ptr<entry>> entries;
		std::array<std::atomic<unsigned>, 2> active{ };
		std::filesystem::path root;
		std::unordered_map<std::string, std::string> inspected;
	};

	previews::previews( ) = default;

	previews::~previews( )
	{
		clear( );
	}

	void previews::clear( )
	{
		if ( !state_ )
		{
			return;
		}
		for ( const auto& [ key, value ] : state_->entries )
		{
			if ( value->job )
			{
				value->job.wait( );
			}
		}

		xdraw::wait_renderer_idle( );
		state_.reset( );
	}

	const image* previews::acquire( const std::string& model, bool inspection, std::string_view weapon_view )
	{
		if ( model.empty( ) )
		{
			return nullptr;
		}

		if ( !state_ )
		{
			state_ = std::make_unique<state>( );
		}
		auto& s = *state_;
		if ( s.root.empty( ) )
		{
			s.root = game_path::csgo_directory( ).value_or( std::filesystem::path{ } );
		}
		if ( s.root.empty( ) )
		{
			return nullptr;
		}

		const auto weapon = weapon_view.empty( ) ? "weapons/models/revolver/weapon_pist_revolver.vmdl" : weapon_view;
		auto key = model + ( inspection ? "#inspect#" : "#tile" );
		if ( inspection )
		{
			key += weapon;
		}

		const auto now = game_path::ticks( );
		if ( inspection )
		{
			s.inspected[ model ] = key;
		}
		auto found = s.entries.find( key );
		if ( found == s.entries.end( ) )
		{
			auto& active = s.active[ inspection ];
			if ( active.load( std::memory_order_acquire ) >= 2 )
			{
				return nullptr;
			}

			while ( s.entries.size( ) >= 48 )
			{
				auto oldest = s.entries.end( );
				for ( auto i = s.entries.begin( ); i != s.entries.end( ); ++i )
				{
					if ( i->second->progress.load( std::memory_order_acquire ) != phase::loading &&
						 i->second->job.complete( ) && now - i->second->touched > 2000 &&
						 ( oldest == s.entries.end( ) || i->second->touched < oldest->second->touched ) )
					{
						oldest = i;
					}
				}
				if ( oldest == s.entries.end( ) )
				{
					return nullptr;
				}
				xdraw::wait_renderer_idle( );
				s.entries.erase( oldest );
			}

			auto value = std::make_shared<entry>( );
			value->inspection = inspection;
			value->touched = now;
			value->result.width = inspection ? model_thumbnail::inspect_width : model_thumbnail::width;
			value->result.height = inspection ? model_thumbnail::inspect_height : model_thumbnail::height;

			const bool is_viewmodel = model == "weapons/models/shared/arms/weapon_arms.vmdl";
			auto load_preview = [ value, root = s.root, model, weapon = std::string( weapon ), is_viewmodel, &active ] {
				try
				{
					const auto [ width, height ] = std::pair{ value->result.width, value->result.height };
					std::optional<std::filesystem::path> cached_tile;
					if ( !value->inspection )
					{
						try
						{
							cached_tile = preview_cache::path_for( preview_cache::directory( ), root, model, width, height );
							if ( cached_tile )
							{
								if ( auto pixels = preview_cache::read( *cached_tile, width, height ) )
								{
									value->pixels = std::move( *pixels );
									value->progress.store( phase::ready, std::memory_order_release );
									active.fetch_sub( 1, std::memory_order_acq_rel );
									return;
								}
							}
						}
						catch ( ... )
						{
							cached_tile.reset( );
						}
					}

					if ( is_viewmodel )
					{
						value->viewmodel = load_viewmodel_sequence( root, weapon );
						const auto& sequence = *value->viewmodel;
						value->assets = std::make_shared<model_animation::library>(
							root, sequence.character, sequence.idle->weapon, sequence.idle->motion );
						value->actor = std::make_shared<const model_animation::actor>( root, model, *value->assets );
					}
					else
					{
						std::string reason;
						value->assets = model_animation::shared_library( root, &reason );
						if ( !value->assets )
						{
							throw std::runtime_error( reason );
						}
						value->actor = model_animation::shared_actor( root, model, *value->assets );
					}

					if ( value->inspection )
					{
						value->weapon = shared_weapon( root, weapon, !is_viewmodel );
					}
					if ( !value->inspection )
					{
						std::vector<model_thumbnail::part> parts;
						parts.reserve( value->actor->parts.size( ) );
						const auto& assets = *value->assets;
						auto source = assets.idle.sample( assets.character, .5f );
						auto pose = value->actor->pose( assets, source );
						for ( const auto& source_part : value->actor->parts )
						{
							model_thumbnail::part p;
							p.vertices = source_part.vertices;
							p.indices = source_part.indices;
							p.color = source_part.color;
							p.front_x = source_part.front_x;
							p.front_y = source_part.front_y;
							auto skin = model_animation::skin( source_part, value->actor->skeleton, pose );
							for ( auto& v : p.vertices )
							{
								using namespace DirectX;
								auto original = XMVectorSet( v.x, v.y, v.z, 1 ), posed = XMVectorZero( );
								for ( int k = 0; k < 4; k++ )
								{
									if ( v.weights[ k ] > 0 )
									{
										posed = XMVectorAdd(
											posed, XMVectorScale( XMVector3TransformCoord(
																	  original, model_animation::load(
																					skin[ v.bones[ k ] ] ) ),
																  v.weights[ k ] ) );
									}
								}
								v.x = XMVectorGetX( posed );
								v.y = XMVectorGetY( posed );
								v.z = XMVectorGetZ( posed );
							}
							parts.push_back( std::move( p ) );
						}
						auto pixels = model_thumbnail::render( std::move( parts ), width * 2, height * 2 );
						value->pixels = antialias( std::move( pixels ), width, height );
						if ( cached_tile )
						{
							try
							{
								preview_cache::write( *cached_tile, width, height, value->pixels );
							}
							catch ( ... )
							{
							}
						}
					}

					value->progress.store( phase::ready, std::memory_order_release );
				}
				catch ( ... )
				{
					value->progress.store( phase::failed, std::memory_order_release );
				}
				active.fetch_sub( 1, std::memory_order_acq_rel );
			};

			found = s.entries.emplace( key, value ).first;
			active.fetch_add( 1, std::memory_order_acq_rel );
			try
			{
				const auto priority = inspection ? threadpool::job_priority::high : threadpool::job_priority::low;
				value->job = threadpool::run( std::move( load_preview ), priority );
			}
			catch ( ... )
			{
			}

			if ( !value->job )
			{
				active.fetch_sub( 1, std::memory_order_acq_rel );
				value->progress.store( phase::failed, std::memory_order_release );
			}
		}

		auto& value = *found->second;
		value.touched = now;
		value.requested = true;
		if ( value.progress.load( std::memory_order_acquire ) == phase::ready )
		{
			try
			{
				if ( value.inspection )
				{
					unsigned resident = 0;
					for ( const auto& [ key, e ] : s.entries )
					{
						if ( e->scene )
						{
							++resident;
						}
					}
					// Keep both team models and their current weapon scenes resident. A
					// team switch must not evict the other agent and force a full reload.
					if ( resident >= 4 )
					{
						auto oldest = s.entries.end( );
						for ( auto i = s.entries.begin( ); i != s.entries.end( ); ++i )
						{
							if ( i->second->scene && !i->second->requested && i->second->job.complete( ) &&
								 ( oldest == s.entries.end( ) || i->second->touched < oldest->second->touched ) )
							{
								oldest = i;
							}
						}
						if ( oldest == s.entries.end( ) )
						{
							return nullptr;
						}
						xdraw::wait_renderer_idle( );
						s.entries.erase( oldest );
					}
					value.scene = std::make_unique<animated_scene>( value.actor, value.assets, value.weapon, value.viewmodel );
					value.result.texture = value.scene->texture( );
					value.result.width = value.result.texture->width;
					value.result.height = value.result.texture->height;
				}
				else
				{
					value.result.texture = xdraw::create_srv_from_rgba( value.pixels.data( ), value.result.width,
																		value.result.height, true );
				}
			}
			catch ( ... )
			{
				value.scene.reset( );
			}
			if ( !value.inspection )
			{
				value.actor.reset( );
				value.assets.reset( );
			}
			value.pixels = { };
			value.progress.store( value.result.texture ? phase::uploaded : phase::failed, std::memory_order_release );
		}

		return value.progress.load( std::memory_order_acquire ) == phase::uploaded ? &value.result : nullptr;
	}

	const image* previews::request( const std::string& model )
	{
		return acquire( model, false );
	}

	const image* previews::inspect( const std::string& model, std::uint64_t session, std::string_view weapon, const visual_options& options )
	{
		const auto* result = acquire( model, true, weapon );
		if ( state_ )
		{
			auto key = state_->inspected.find( model );
			if ( key != state_->inspected.end( ) )
			{
				auto i = state_->entries.find( key->second );
				if ( i != state_->entries.end( ) )
				{
					auto& value = *i->second;
					if ( value.session != session )
					{
						if ( !options.shared_weapon_timeline )
						{
							value.started = 0;
						}
						value.session = session;
					}

					if ( result && !value.started )
					{
						value.started = game_path::ticks( );
					}
					if ( result && value.scene && value.started )
					{
						const auto timing=animation_time(options,game_path::ticks(),value.started,session);
						value.scene->prepare( timing.seconds, timing.idle, options );
						value.result.glow_texture = value.scene->glow_texture( );
						value.result.bounds = value.scene->bounds( );
						value.result.skeleton = value.scene->skeleton( );
					}
				}
			}
		}

		return result;
	}

	void previews::begin_frame( )
	{
		if ( state_ )
		{
			for ( auto& [ key, value ] : state_->entries )
			{
				value->requested = false;
			}
		}
	}

	void previews::record( VkCommandBuffer command )
	{
		if ( !state_ )
		{
			return;
		}
		for ( auto& [ key, value ] : state_->entries )
		{
			if ( value->requested && value->scene && value->started )
			{
				value->scene->record( command );
			}
		}
	}

	const char* previews::status( const std::string& model ) const
	{
		if ( !state_ )
		{
			return "loading preview";
		}
		auto i = state_->entries.find( model + "#tile" );
		if ( i == state_->entries.end( ) )
		{
			return "loading preview";
		}
		switch ( i->second->progress.load( std::memory_order_acquire ) )
		{
		case phase::failed:
			return "preview unavailable";
		case phase::uploaded:
			return "3D preview";
		default:
			return "loading preview";
		}
	}

	const char* previews::inspection_status( const std::string& model ) const
	{
		if ( !state_ )
		{
			return "loading preview";
		}
		auto key = state_->inspected.find( model );
		if ( key == state_->inspected.end( ) )
		{
			return "loading preview";
		}
		auto i = state_->entries.find( key->second );
		if ( i == state_->entries.end( ) )
		{
			return "loading preview";
		}
		switch ( i->second->progress.load( std::memory_order_acquire ) )
		{
		case phase::failed:
			return "preview unavailable";
		case phase::uploaded:
			return "3D preview";
		default:
			return "loading preview";
		}
	}
} // namespace native_preview
