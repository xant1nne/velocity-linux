
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#include <core/features/changer/econ_item_system.hpp>
#include <utilities/game_path.hpp>
#include <utilities/vpk_catalog.hpp>
#include <utilities/utf8_text.hpp>
#include <external/bc7.hpp>
#include <external/nlohmann/json.hpp>
#include <lz4.h>
#include <dlfcn.h>
namespace features::changer {
	namespace {
		template <class T> T read_value( const void* p )
		{
			T result{ };
			std::memcpy( &result, p, sizeof( result ) );
			return result;
		}
		std::string inventory_model_key( std::string path )
		{
			std::replace( path.begin( ), path.end( ), '\\', '/' );
			path = utf8_text::lower( path );
			if ( path.ends_with( ".vmdl_c" ) )
			{
				path.resize( path.size( ) - 2 );
			}
			return path;
		}
	} // namespace
	const econ_item_system::item_def* econ_item_system::find_def( std::int16_t def_index ) const
	{
		const auto it = this->m_def_index_map.find( def_index );
		if ( it == this->m_def_index_map.end( ) )
		{
			return nullptr;
		}

		return &this->m_item_defs[ it->second ];
	}

	const econ_item_system::paint_kit* econ_item_system::find_paint_kit( int id ) const
	{
		const auto it = this->m_paint_kit_map.find( id );
		if ( it == this->m_paint_kit_map.end( ) )
		{
			return nullptr;
		}

		return &this->m_paint_kits[ it->second ];
	}

	const econ_item_system::skin_image* econ_item_system::get_skin_image( const std::string& image_inventory )
	{
		if ( image_inventory.empty( ) )
		{
			return nullptr;
		}

		std::lock_guard lock( this->m_image_mutex );

		auto it = this->m_image_cache.find( image_inventory );
		if ( it == this->m_image_cache.end( ) )
		{
			auto entry = std::make_shared<image_entry>( );
			entry->last_use = m_image_frame;
			it = this->m_image_cache.emplace( image_inventory, std::move( entry ) ).first;
			this->request_decode( image_inventory );
			return nullptr;
		}

		it->second->last_use = m_image_frame;
		const auto state = it->second->state.load( std::memory_order_acquire );
		if ( state == image_state::ready )
		{
			return &it->second->image;
		}

		if ( state == image_state::decoded )
		{
			if ( this->finalize_texture( *it->second ) )
			{
				return &it->second->image;
			}
		}

		return nullptr;
	}

	const econ_item_system::skin_image* econ_item_system::get_skin_image( std::int16_t def_index, int paint_kit_id )
	{
		const auto def = this->find_def( def_index );
		if ( !def )
		{
			return nullptr;
		}

		const auto pk = ( paint_kit_id != 0 ) ? this->find_paint_kit( paint_kit_id ) : nullptr;
		const auto path = this->build_skin_image_path( def, pk );

		return this->get_skin_image( path );
	}

	int econ_item_system::combined_rarity( std::int16_t def_index, int paint_kit_id ) const
	{
		auto weapon_rarity{ 0 };
		auto paint_rarity{ 0 };
		auto category{ item_category::other };

		if ( const auto def = this->find_def( def_index ) )
		{
			weapon_rarity = def->rarity;
			category = def->category;
		}

		if ( const auto pk = this->find_paint_kit( paint_kit_id ) )
		{
			paint_rarity = pk->rarity;
		}

		if ( category == item_category::knife )
		{
			return 5;
		}

		return std::clamp( weapon_rarity + paint_rarity - 2, 0, 7 );
	}

	void econ_item_system::build_indices( )
	{
		this->m_model_inventory_images.clear( );
		for ( auto i = 0ull; i < this->m_item_defs.size( ); i++ )
		{
			const auto& def = this->m_item_defs[ i ];
			this->m_def_index_map[ def.def_index ] = i;
			if ( !def.model_player.empty( ) && !def.image_inventory.empty( ) )
			{
				this->m_model_inventory_images.try_emplace( inventory_model_key( def.model_player ),
															def.image_inventory );
			}

			switch ( def.category )
			{
			case item_category::knife:
				this->m_knives.push_back( &def );
				break;
			case item_category::glove:
				this->m_gloves.push_back( &def );
				break;
			case item_category::agent:
				this->m_agents.push_back( &def );
				break;
			case item_category::gun:
				this->m_guns.push_back( &def );
				break;
			default:
				break;
			}
		}

		for ( auto i = 0ull; i < this->m_paint_kits.size( ); i++ )
		{
			this->m_paint_kit_map[ this->m_paint_kits[ i ].id ] = i;
		}
	}

	void econ_item_system::build_skin_index( )
	{
		std::unordered_map<std::string, int> pk_by_name;
		pk_by_name.reserve( this->m_paint_kits.size( ) );

		for ( const auto& pk : this->m_paint_kits )
		{
			pk_by_name.emplace( pk.name, pk.id );
		}

		std::unordered_map<std::string, std::int16_t> def_by_name;
		def_by_name.reserve( this->m_item_defs.size( ) );

		for ( const auto& d : this->m_item_defs )
		{
			if ( !d.name.empty( ) )
			{
				def_by_name.emplace( d.name, d.def_index );
			}
		}

		constexpr std::string_view prefix{ "econ/default_generated/" };
		constexpr std::string_view suffix{ "_light_png" };

		for ( const auto& [ path, _ ] : this->m_vpk_index )
		{
			if ( !path.starts_with( prefix ) || !path.ends_with( suffix ) )
			{
				continue;
			}

			std::string_view stem( path );
			stem.remove_prefix( prefix.size( ) );
			stem.remove_suffix( suffix.size( ) );

			std::int16_t def_idx{ -1 };
			std::string_view pk_name;

			for ( auto i = stem.find( '_', 1 ); i != std::string_view::npos; i = stem.find( '_', i + 1 ) )
			{
				const auto candidate = std::string( stem.substr( 0, i ) );
				const auto it = def_by_name.find( candidate );

				if ( it == def_by_name.end( ) )
				{
					continue;
				}

				def_idx = it->second;
				pk_name = stem.substr( i + 1 );
			}

			if ( def_idx == -1 || pk_name.empty( ) )
			{
				continue;
			}

			const auto pk_it = pk_by_name.find( std::string( pk_name ) );
			if ( pk_it == pk_by_name.end( ) )
			{
				continue;
			}

			this->m_skins.push_back( { def_idx, pk_it->second } );
		}
	}

	econ_item_system::item_category econ_item_system::classify( const char* item_class, int loadout_slot )
	{
		if ( loadout_slot == 38 )
		{
			return item_category::agent;
		}

		if ( loadout_slot == 41 )
		{
			return item_category::glove;
		}

		if ( std::strncmp( item_class, "weapon_knife", 12 ) == 0 || std::strcmp( item_class, "weapon_bayonet" ) == 0 )
		{
			return item_category::knife;
		}

		if ( std::strncmp( item_class, "weapon_", 7 ) == 0 )
		{
			if ( std::strcmp( item_class, "weapon_flashbang" ) == 0 ||
				 std::strcmp( item_class, "weapon_hegrenade" ) == 0 ||
				 std::strcmp( item_class, "weapon_smokegrenade" ) == 0 ||
				 std::strcmp( item_class, "weapon_molotov" ) == 0 || std::strcmp( item_class, "weapon_decoy" ) == 0 ||
				 std::strcmp( item_class, "weapon_incgrenade" ) == 0 || std::strcmp( item_class, "weapon_c4" ) == 0 ||
				 std::strcmp( item_class, "weapon_healthshot" ) == 0 ||
				 std::strcmp( item_class, "weapon_taser" ) == 0 || std::strcmp( item_class, "weapon_knifegg" ) == 0 )
			{
				return item_category::other;
			}

			return item_category::gun;
		}

		return item_category::other;
	}

	bool econ_item_system::decode_vtex( std::span<const std::byte> data, image_entry& out )
	{
		const auto raw = reinterpret_cast<const std::uint8_t*>( data.data( ) );
		const auto size = data.size( );

		if ( size < 28 )
		{
			return false;
		}

		const auto file_size = read_value<std::uint32_t>( raw + 0x00 );
		const auto header_version = read_value<std::uint16_t>( raw + 0x04 );
		const auto block_count = read_value<std::uint32_t>( raw + 0x0C );

		if ( header_version != 12 || block_count == 0 || block_count > 64 )
		{
			return false;
		}

		constexpr auto block_header_size{ 16u };
		constexpr auto block_entry_size{ 12u };
		constexpr auto data_fourcc{ 'D' | ( 'A' << 8 ) | ( 'T' << 16 ) | ( 'A' << 24 ) };

		const std::uint8_t* data_block{ nullptr };
		auto data_block_offset{ 0ull };

		for ( auto i = 0u; i < block_count; i++ )
		{
			const auto entry_pos = block_header_size + i * block_entry_size;
			if ( static_cast<std::size_t>( entry_pos ) + block_entry_size > size )
			{
				break;
			}

			const auto type = read_value<std::uint32_t>( raw + entry_pos );
			const auto offset = read_value<std::uint32_t>( raw + entry_pos + 4 );

			if ( type != data_fourcc )
			{
				continue;
			}

			const auto data_start = static_cast<std::size_t>( entry_pos ) + 4 + offset;
			if ( static_cast<std::size_t>( data_start ) + 0x28 > size )
			{
				return false;
			}

			data_block = raw + data_start;
			data_block_offset = data_start;
			break;
		}

		if ( !data_block )
		{
			return false;
		}

		const auto width = static_cast<std::uint32_t>( read_value<std::uint16_t>( data_block + 0x14 ) );
		const auto height = static_cast<std::uint32_t>( read_value<std::uint16_t>( data_block + 0x16 ) );
		const auto format = read_value<std::uint8_t>( data_block + 0x1A );
		const auto mip_count = static_cast<std::uint32_t>( read_value<std::uint8_t>( data_block + 0x1B ) );
		const auto extra_data_offset = read_value<std::uint32_t>( data_block + 0x20 );
		const auto extra_data_count = read_value<std::uint32_t>( data_block + 0x24 );

		if ( width == 0 || height == 0 || width > 4096 || height > 4096 || mip_count == 0 || mip_count > 13 ||
			 extra_data_count > 64 )
		{
			return false;
		}

		auto dxgi_format{ 0 };
		auto block_bytes{ 0u };
		auto bytes_per_pixel{ 0u };

		switch ( format )
		{
		case 1:
			dxgi_format = 1;
			block_bytes = 8;
			break;
		case 2:
			dxgi_format = 2;
			block_bytes = 16;
			break;
		case 4:
			dxgi_format = 4;
			bytes_per_pixel = 4;
			break;
		case 19:
			dxgi_format = 19;
			block_bytes = 16;
			break;
		case 20:
			dxgi_format = 20;
			block_bytes = 16;
			break;
		case 27:
			dxgi_format = 27;
			block_bytes = 8;
			break;
		case 28:
			dxgi_format = 28;
			bytes_per_pixel = 4;
			break;
		default:
			return false;
		}

		auto calc_mip_size = [ & ]( std::uint32_t w, std::uint32_t h ) -> std::uint32_t {
			if ( block_bytes > 0 )
			{
				const auto bw = std::max( 4u, ( w + 3u ) & ~3u );
				const auto bh = std::max( 4u, ( h + 3u ) & ~3u );
				return ( bw / 4 ) * ( bh / 4 ) * block_bytes;
			}

			return w * h * bytes_per_pixel;
		};

		constexpr auto extra_compressed_mip_size{ 4u };
		auto is_compressed{ false };
		const std::uint32_t* compressed_sizes{ nullptr };
		auto compressed_sizes_count{ 0u };

		if ( extra_data_count > 0 )
		{
			const auto table_pos = static_cast<std::size_t>( 0x20 ) + extra_data_offset;

			for ( auto i = 0u; i < extra_data_count; i++ )
			{
				const auto entry_pos = table_pos + static_cast<std::size_t>( i ) * 12;
				if ( data_block_offset + entry_pos + 12 > size )
				{
					return false;
				}

				const auto etype = read_value<std::uint32_t>( data_block + entry_pos );
				const auto eoff = read_value<std::uint32_t>( data_block + entry_pos + 4 );
				const auto esize = read_value<std::uint32_t>( data_block + entry_pos + 8 );

				if ( etype != extra_compressed_mip_size )
				{
					continue;
				}

				const auto body_pos = entry_pos + 4 + eoff;
				if ( data_block_offset + body_pos + 12 > size || esize < 12 )
				{
					return false;
				}

				const auto int1 = read_value<std::uint32_t>( data_block + body_pos );
				const auto mips_offset = read_value<std::uint32_t>( data_block + body_pos + 4 );
				const auto mips_count_in_table = read_value<std::uint32_t>( data_block + body_pos + 8 );

				if ( int1 > 1 || mips_count_in_table != mip_count )
				{
					return false;
				}

				const auto array_pos = body_pos + 4 + mips_offset;
				if ( data_block_offset + array_pos + mips_count_in_table * 4u > size )
				{
					return false;
				}

				is_compressed = ( int1 == 1 );
				compressed_sizes = reinterpret_cast<const std::uint32_t*>( data_block + array_pos );
				compressed_sizes_count = mips_count_in_table;
				break;
			}
		}

		const auto pixel_start = static_cast<std::size_t>( file_size );
		if ( pixel_start >= size )
		{
			return false;
		}

		auto on_disk_size_for = [ & ]( std::uint32_t mip_level ) -> std::uint32_t {
			const auto mw = std::max( 1u, width >> mip_level );
			const auto mh = std::max( 1u, height >> mip_level );
			const auto uncompressed = calc_mip_size( mw, mh );

			if ( !is_compressed || compressed_sizes == nullptr || mip_level >= compressed_sizes_count )
			{
				return uncompressed;
			}

			const auto compressed =
				read_value<std::uint32_t>( reinterpret_cast<const std::uint8_t*>( compressed_sizes ) + mip_level * 4 );
			return ( compressed >= uncompressed ) ? uncompressed : compressed;
		};

		std::vector<std::vector<std::uint8_t>> mip_buffers( 1 );
		auto cursor = pixel_start;

		for ( auto j = mip_count; j-- > 0u; )
		{
			const auto on_disk = on_disk_size_for( j );

			if ( cursor + on_disk > size )
			{
				return false;
			}

			if ( j == 0 )
			{
				const auto uncompressed = calc_mip_size( width, height );
				mip_buffers[ 0 ].resize( uncompressed );

				if ( !is_compressed || on_disk >= uncompressed )
				{
					if ( on_disk != uncompressed )
					{
						return false;
					}

					std::memcpy( mip_buffers[ 0 ].data( ), raw + cursor, uncompressed );
				}
				else
				{
					const auto decoded =
						LZ4_decompress_safe( reinterpret_cast<const char*>( raw + cursor ),
											 reinterpret_cast<char*>( mip_buffers[ 0 ].data( ) ),
											 static_cast<int>( on_disk ), static_cast<int>( uncompressed ) );
					if ( decoded != static_cast<int>( uncompressed ) )
					{
						return false;
					}
				}
			}

			cursor += on_disk;
		}

		out.mip_buffers = std::move( mip_buffers );
		out.width = width;
		out.height = height;
		out.format = dxgi_format;

		return true;
	}

	std::string econ_item_system::build_skin_image_path( const item_def* def, const paint_kit* pk ) const
	{
		if ( !pk || pk->id == 0 )
		{
			return def->image_inventory;
		}

		std::string_view base = def->image_inventory;
		if ( base.empty( ) )
		{
			base = def->name;
		}

		auto slash = base.find_last_of( '/' );
		std::string_view stem = ( slash == std::string_view::npos ) ? base : base.substr( slash + 1 );

		return std::string( "econ/default_generated/" ) + std::string( stem ) + "_" + pk->name + "_light";
	}

} // namespace features::changer

namespace features::changer {
	bool econ_item_system::initialize( )
	{
		if ( m_vpk_indexed )
		{
			return !m_item_defs.empty( );
		}
		m_vpk_indexed = true;
		try
		{
			if ( !load_catalog( ) )
			{
				return false;
			}
			build_indices( );
			build_skin_index( );
			std::fprintf( stderr, "[velocity] catalog: %zu items, %zu paint kits, %zu skins\n",
						  m_item_defs.size( ), m_paint_kits.size( ), m_skins.size( ) );
			return true;
		}
		catch ( const std::exception& e )
		{
			std::fprintf( stderr, "[velocity] catalog unavailable: %s\n", e.what( ) );
			return false;
		}
	}
	bool econ_item_system::load_catalog( )
	{
		const auto directory = game_path::csgo_directory( );
		if ( !directory )
		{
			return false;
		}
		const auto catalog = vpk_catalog::extract( *directory );
		std::vector<item_def> definitions;
		std::vector<paint_kit> paints;
		for ( const auto& j : catalog.at( "definitions" ) )
		{
			item_def d;
			d.def_index = j.at( "def_index" );
			d.name = j.at( "name" );
			d.item_class = j.at( "item_class" );
			d.localized_name = j.at( "localized_name" );
			d.model_player = j.at( "model_player" );
			d.image_inventory = j.at( "image_inventory" );
			d.loadout_slot = j.at( "loadout_slot" );
			d.used_by_classes = j.at( "used_by_classes" );
			d.rarity = j.at( "rarity" );
			const auto type = j.at( "category" ).get<std::string>( );
			d.category = type == "gun"	   ? item_category::gun
						 : type == "knife" ? item_category::knife
						 : type == "glove" ? item_category::glove
						 : type == "agent" ? item_category::agent
										   : item_category::other;
			definitions.push_back( std::move( d ) );
		}
		for ( const auto& j : catalog.at( "paint_kits" ) )
		{
			paint_kit p;
			p.id = j.at( "id" );
			p.name = j.at( "name" );
			p.desc_token = j.at( "desc_token" );
			p.name_token = j.at( "name_token" );
			p.localized_name = j.at( "localized_name" );
			p.wear_min = j.at( "wear_min" );
			p.wear_max = j.at( "wear_max" );
			p.legacy_model = j.at( "legacy_model" );
			p.rarity = j.at( "rarity" );
			paints.push_back( std::move( p ) );
		}
		std::unordered_map<std::string, vpk_file_entry> images;
		for ( const auto& [ key, j ] : catalog.at( "images" ).items( ) )
		{
			vpk_file_entry entry;
			entry.archive_index = j.at( 0 );
			entry.offset = j.at( 1 );
			entry.length = j.at( 2 );
			const auto prefix = j.at( 3 ).get<std::string>( );
			if ( prefix.size( ) % 2 || prefix.size( ) > 131070 )
			{
				throw std::runtime_error( "invalid VPK preload" );
			}
			for ( std::size_t i = 0; i < prefix.size( ); i += 2 )
			{
				const auto digit = []( char c ) -> int {
					return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
				};
				auto hi = digit( prefix[ i ] ), lo = digit( prefix[ i + 1 ] );
				if ( hi < 0 || lo < 0 )
				{
					throw std::runtime_error( "invalid VPK preload" );
				}
				entry.preload.push_back( std::byte( ( hi << 4 ) | lo ) );
			}
			images.emplace( key, std::move( entry ) );
		}
		m_item_defs = std::move( definitions );
		m_paint_kits = std::move( paints );
		m_vpk_index = std::move( images );
		m_vpk_directory = *directory;
		m_embedded_data_offset = catalog.at( "embedded_data_offset" );
		return !m_item_defs.empty( ) && !m_paint_kits.empty( );
	}
	std::string econ_item_system::inventory_image_for_model( const std::string& model_path ) const
	{
		auto path = utf8_text::lower( model_path );
		std::replace( path.begin( ), path.end( ), '\\', '/' );
		if ( path.ends_with( ".vmdl_c" ) )
		{
			path.resize( path.size( ) - 2 );
		}
		const auto found = m_model_inventory_images.find( path );
		return found == m_model_inventory_images.end( ) ? std::string{ } : found->second;
	}
	std::vector<std::byte> econ_item_system::read_vpk( const std::string& path )
	{
		std::lock_guard lock( m_vpk_mutex );
		if ( path.starts_with( "loose:" ) )
		{
			auto relative = std::filesystem::path( path.substr( 6 ) );
			if ( relative.is_absolute( ) || relative.extension( ) != ".vtex_c" )
			{
				return { };
			}
			for ( auto& part : relative )
			{
				if ( part == ".." )
				{
					return { };
				}
			}
			std::error_code error;
			const auto root = std::filesystem::canonical( m_vpk_directory, error );
			if ( error )
			{
				return { };
			}
			const auto file = std::filesystem::canonical( root / relative, error );
			if ( error )
			{
				return { };
			}
			const auto inside = file.lexically_relative( root );
			for ( auto& part : inside )
			{
				if ( part == ".." )
				{
					return { };
				}
			}
			auto size = std::filesystem::file_size( file, error );
			if ( error || size > 32 * 1024 * 1024 )
			{
				return { };
			}
			std::ifstream stream( file, std::ios::binary );
			std::vector<std::byte> data( size );
			if ( !stream.read( reinterpret_cast<char*>( data.data( ) ), size ) )
			{
				return { };
			}
			return data;
		}
		const auto found = m_vpk_index.find( path );
		if ( found == m_vpk_index.end( ) )
		{
			return { };
		}
		const auto& entry = found->second;
		if ( entry.length > 32 * 1024 * 1024 || entry.preload.size( ) > 65535 )
		{
			return { };
		}
		char name[ 32 ];
		if ( entry.archive_index == 0x7fff )
		{
			std::snprintf( name, sizeof( name ), "pak01_dir.vpk" );
		}
		else
		{
			std::snprintf( name, sizeof( name ), "pak01_%03u.vpk", entry.archive_index );
		}
		std::ifstream stream( m_vpk_directory / name, std::ios::binary );
		if ( !stream )
		{
			return { };
		}
		stream.seekg( std::uint64_t( entry.offset ) + ( entry.archive_index == 0x7fff ? m_embedded_data_offset : 0 ) );
		std::vector<std::byte> data( entry.preload.size( ) + entry.length );
		std::copy( entry.preload.begin( ), entry.preload.end( ), data.begin( ) );
		if ( !stream.read( reinterpret_cast<char*>( data.data( ) + entry.preload.size( ) ), entry.length ) )
		{
			return { };
		}
		return data;
	}
	void econ_item_system::request_decode( const std::string& path )
	{
		auto entry = m_image_cache.at( path );
		entry->state.store( image_state::loading, std::memory_order_release );
		std::erase_if( m_jobs, []( const auto& job ) { return job.complete( ); } );
		auto job = threadpool::run(
			[ this, path, entry ] {
				try
				{
					const auto data = read_vpk( path.starts_with( "loose:" ) ? path : path + "_png" );
					const auto ok = decode_vtex( data, *entry );
					entry->state.store( ok ? image_state::decoded : image_state::failed, std::memory_order_release );
				}
				catch ( ... )
				{
					entry->state.store( image_state::failed, std::memory_order_release );
				}
			},
			threadpool::job_priority::low );
		if ( job )
		{
			m_jobs.push_back( std::move( job ) );
		}
		else
		{
			entry->state.store( image_state::failed, std::memory_order_release );
		}
	}
	namespace {
		std::array<std::uint8_t, 4> rgb565( std::uint16_t c )
		{
			return { std::uint8_t( ( ( c >> 11 ) & 31 ) * 255 / 31 ), std::uint8_t( ( ( c >> 5 ) & 63 ) * 255 / 63 ),
					 std::uint8_t( ( c & 31 ) * 255 / 31 ), 255 };
		}
		void decode_blocks( const std::uint8_t* source, std::uint8_t* target, int width, int height, int format )
		{
			const int stride = format == 1 || format == 27 ? 8 : 16;
			for ( int y = 0; y < height; y += 4 )
			{
				for ( int x = 0; x < width; x += 4, source += stride )
				{
					std::array<std::array<std::uint8_t, 4>, 4> colors{ };
					std::array<std::uint8_t, 8> alpha{ };
					std::uint64_t alpha_bits = 0;
					std::uint32_t indices = 0;
					if ( format == 2 || format == 27 )
					{
						alpha[ 0 ] = source[ 0 ];
						alpha[ 1 ] = source[ 1 ];
						if ( alpha[ 0 ] > alpha[ 1 ] )
						{
							for ( int i = 1; i <= 6; i++ )
							{
								alpha[ i + 1 ] = ( ( 7 - i ) * alpha[ 0 ] + i * alpha[ 1 ] ) / 7;
							}
						}
						else
						{
							for ( int i = 1; i <= 4; i++ )
							{
								alpha[ i + 1 ] = ( ( 5 - i ) * alpha[ 0 ] + i * alpha[ 1 ] ) / 5;
							}
							alpha[ 6 ] = 0;
							alpha[ 7 ] = 255;
						}
						for ( int i = 0; i < 6; i++ )
						{
							alpha_bits |= std::uint64_t( source[ 2 + i ] ) << ( i * 8 );
						}
					}
					if ( format != 27 )
					{
						const auto* c = source + ( format == 2 ? 8 : 0 );
						auto a = read_value<std::uint16_t>( c ), b = read_value<std::uint16_t>( c + 2 );
						colors[ 0 ] = rgb565( a );
						colors[ 1 ] = rgb565( b );
						for ( int channel = 0; channel < 3; channel++ )
						{
							if ( a > b || format == 2 )
							{
								colors[ 2 ][ channel ] = ( 2 * colors[ 0 ][ channel ] + colors[ 1 ][ channel ] ) / 3;
								colors[ 3 ][ channel ] = ( colors[ 0 ][ channel ] + 2 * colors[ 1 ][ channel ] ) / 3;
							}
							else
							{
								colors[ 2 ][ channel ] = ( colors[ 0 ][ channel ] + colors[ 1 ][ channel ] ) / 2;
								colors[ 3 ][ channel ] = 0;
							}
						}
						colors[ 2 ][ 3 ] = 255;
						colors[ 3 ][ 3 ] = a > b || format == 2 ? 255 : 0;
						indices = read_value<std::uint32_t>( c + 4 );
					}
					for ( int row = 0; row < 4; row++ )
					{
						for ( int col = 0; col < 4; col++ )
						{
							const int pixel = row * 4 + col;
							if ( x + col >= width || y + row >= height )
							{
								continue;
							}
							auto color = colors[ ( indices >> ( pixel * 2 ) ) & 3 ];
							if ( format == 27 )
							{
								color = { alpha[ ( alpha_bits >> ( pixel * 3 ) ) & 7 ],
										  alpha[ ( alpha_bits >> ( pixel * 3 ) ) & 7 ],
										  alpha[ ( alpha_bits >> ( pixel * 3 ) ) & 7 ], 255 };
							}
							else if ( format == 2 )
							{
								color[ 3 ] = alpha[ ( alpha_bits >> ( pixel * 3 ) ) & 7 ];
							}
							std::memcpy( target + ( ( y + row ) * width + x + col ) * 4, color.data( ), 4 );
						}
					}
				}
			}
		}
	} // namespace
	bool econ_item_system::finalize_texture( image_entry& entry )
	{
		if ( entry.mip_buffers.empty( ) )
		{
			return false;
		}
		auto& data = entry.mip_buffers.front( );
		std::vector<std::uint8_t> pixels( std::size_t( entry.width ) * entry.height * 4 );
		switch ( entry.format )
		{
		case 20:
			bc7::decode_image( data.data( ), pixels.data( ), entry.width, entry.height );
			break;
		case 1:
		case 2:
		case 27:
			decode_blocks( data.data( ), pixels.data( ), entry.width, entry.height, entry.format );
			break;
		case 4:
			pixels = std::move( data );
			break;
		case 28:
			pixels = std::move( data );
			for ( std::size_t i = 0; i < pixels.size( ); i += 4 )
			{
				std::swap( pixels[ i ], pixels[ i + 2 ] );
			}
			break;
		default:
			entry.state.store( image_state::failed, std::memory_order_release );
			return false;
		}
		entry.image.srv = xdraw::create_srv_from_rgba( pixels.data( ), entry.width, entry.height );
		entry.image.width = entry.width;
		entry.image.height = entry.height;
		entry.mip_buffers.clear( );
		entry.state.store( entry.image.srv ? image_state::ready : image_state::failed, std::memory_order_release );
		return bool( entry.image.srv );
	}
	void econ_item_system::flush_skin_images( )
	{

		for ( auto& job : m_jobs )
		{
			job.wait( );
		}
		m_jobs.clear( );
		std::lock_guard lock( m_image_mutex );
		m_image_cache.clear( );
	}
} // namespace features::changer

namespace features::changer {
	void econ_item_system::begin_image_frame( )
	{
		++m_image_frame;
		if ( m_image_cache.size( ) <= 512 )
		{
			return;
		}

		xdraw::wait_renderer_idle( );
		std::vector<std::pair<std::uint64_t, std::string>> order;
		for ( const auto& [ key, entry ] : m_image_cache )
		{
			order.emplace_back( entry->last_use, key );
		}
		std::sort( order.begin( ), order.end( ) );
		for ( const auto& [ used, key ] : order )
		{
			if ( m_image_cache.size( ) <= 384 )
			{
				break;
			}
			m_image_cache.erase( key );
		}
	}
} // namespace features::changer
