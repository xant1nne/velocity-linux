
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once

#include <utilities/model_thumbnail.hpp>
#include <external/directxmath/DirectXMath.h>
#include <memory>

namespace model_animation {
	using namespace DirectX;
	using model_thumbnail::bytes;
	using model_thumbnail::json;
	using model_thumbnail::require;
	struct transform {
		XMFLOAT3 position{ };
		XMFLOAT4 rotation{ 0, 0, 0, 1 };
		float scale{ 1 };
	};
	inline XMMATRIX matrix( const transform& t )
	{
		return XMMatrixScaling( t.scale, t.scale, t.scale ) *
			   XMMatrixRotationQuaternion( XMLoadFloat4( &t.rotation ) ) *
			   XMMatrixTranslation( t.position.x, t.position.y, t.position.z );
	}
	inline XMMATRIX load( const XMFLOAT4X4& m )
	{
		return XMLoadFloat4x4( &m );
	}
	inline XMFLOAT4X4 store( FXMMATRIX m )
	{
		XMFLOAT4X4 out;
		XMStoreFloat4x4( &out, m );
		return out;
	}
	inline XMMATRIX rotation( FXMMATRIX m )
	{
		auto r = m;
		r.r[ 3 ] = XMVectorSet( 0, 0, 0, 1 );
		for ( int i = 0; i < 3; ++i )
		{
			r.r[ i ] = XMVector3Normalize( r.r[ i ] );
		}
		return r;
	}
	inline std::string canonical( std::string n )
	{
		std::transform( n.begin( ), n.end( ), n.begin( ), []( unsigned char c ) { return char( std::tolower( c ) ); } );
		return n;
	}
	inline json data( const std::filesystem::path& root, const std::string& path )
	{
		try
		{
			auto raw = model_thumbnail::file( root, path + "_c" );
			for ( auto& b : model_thumbnail::blocks( raw ) )
			{
				if ( b.tag == "DATA" )
				{
					return model_thumbnail::kv( b.data );
				}
			}
			throw std::runtime_error( "missing DATA block" );
		}
		catch ( const std::exception& e )
		{
			throw std::runtime_error( path + ": " + e.what( ) );
		}
	}

	struct rig {
		std::vector<std::string> names;
		std::vector<int> parents;
		std::vector<size_t> order;
		std::vector<transform> local;
		std::vector<XMFLOAT4X4> bind;
		std::unordered_map<std::string, size_t> lookup;
		void finish( )
		{
			require( !names.empty( ) && names.size( ) <= 4096 && parents.size( ) == names.size( ) &&
					 local.size( ) == names.size( ) );
			bind.resize( names.size( ) );
			std::vector<std::vector<size_t>> children( names.size( ) );
			for ( size_t i = 0; i < names.size( ); ++i )
			{
				require( parents[ i ] >= -1 && parents[ i ] < int( names.size( ) ) && parents[ i ] != int( i ) );
				const auto& t = local[ i ];
				float norm = t.rotation.x * t.rotation.x + t.rotation.y * t.rotation.y + t.rotation.z * t.rotation.z +
							 t.rotation.w * t.rotation.w;
				require( std::isfinite( norm ) && norm > .5f && norm < 1.5f && std::isfinite( t.scale ) &&
						 t.scale > 1e-8f && t.scale < 10000 && std::isfinite( t.position.x ) &&
						 std::isfinite( t.position.y ) && std::isfinite( t.position.z ) );
				if ( parents[ i ] < 0 )
				{
					order.push_back( i );
				}
				else
				{
					children[ parents[ i ] ].push_back( i );
				}
				lookup[ canonical( names[ i ] ) ] = i;
			}
			for ( size_t cursor = 0; cursor < order.size( ); ++cursor )
			{
				auto i = order[ cursor ];
				auto m = matrix( local[ i ] );
				if ( parents[ i ] >= 0 )
				{
					m = m * load( bind[ parents[ i ] ] );
				}
				bind[ i ] = store( m );
				order.insert( order.end( ), children[ i ].begin( ), children[ i ].end( ) );
			}
			require( order.size( ) == names.size( ) );
		}

		static rig nm( const json& j )
		{
			rig out;
			out.names = j.at( "m_boneIDs" ).get<std::vector<std::string>>( );
			out.parents = j.at( "m_parentIndices" ).get<std::vector<int>>( );
			for ( const auto& packed : j.at( "m_parentSpaceReferencePose" ) )
			{
				require( packed.size( ) == 8 );
				transform t;
				for ( int i = 0; i < 3; ++i )
				{
					( &t.position.x )[ i ] = packed[ i ].get<float>( );
				}
				t.scale = packed[ 3 ].get<float>( );
				for ( int i = 0; i < 4; ++i )
				{
					( &t.rotation.x )[ i ] = packed[ i + 4 ].get<float>( );
				}
				out.local.push_back( t );
			}
			out.finish( );
			return out;
		}
		static rig model( const json& j )
		{
			rig out;
			out.names = j.at( "m_boneName" ).get<std::vector<std::string>>( );
			out.parents = j.at( "m_nParent" ).get<std::vector<int>>( );
			for ( size_t b = 0; b < out.names.size( ); ++b )
			{
				transform t;
				for ( int i = 0; i < 3; ++i )
				{
					( &t.position.x )[ i ] = j.at( "m_bonePosParent" ).at( b ).at( i ).get<float>( );
				}
				for ( int i = 0; i < 4; ++i )
				{
					( &t.rotation.x )[ i ] = j.at( "m_boneRotParent" ).at( b ).at( i ).get<float>( );
				}
				t.scale = j.at( "m_boneScaleParent" ).at( b ).get<float>( );
				out.local.push_back( t );
			}
			out.finish( );
			return out;
		}
	};
	inline std::string driver( std::string name, const rig& source )
	{
		name = canonical( std::move( name ) );
		if ( source.lookup.contains( name ) )
		{
			return name;
		}
		for ( auto ending : { "_pt", "_m", "_c", "_y", "_twist", "_" } )
		{
			if ( name.ends_with( ending ) )
			{
				auto candidate = name.substr( 0, name.size( ) - std::strlen( ending ) );
				if ( source.lookup.contains( candidate ) )
				{
					return candidate;
				}
			}
		}
		if ( name.starts_with( "m" ) && source.lookup.contains( name.substr( 1 ) ) )
		{
			return name.substr( 1 );
		}
		return name;
	}
	struct track {
		transform constant;
		XMFLOAT3 range{ };
		float scale_range{ };
		bool rotation_static{ }, translation_static{ }, scale_static{ };
	};
	struct clip {
		unsigned frames{ };
		float duration{ };
		std::vector<uint32_t> offsets;
		bytes poses;
		std::vector<track> tracks;
		std::shared_ptr<clip> weapon;
		std::string weapon_skeleton;
		explicit clip( const json& j )
		{
			frames = j.at( "m_nNumFrames" );
			duration = j.at( "m_flDuration" );
			// Static secondary weapon poses are represented by one frame and a
			// zero duration. A unit duration keeps sampling well-defined.
			if ( frames == 1 && duration == 0.f ) duration = 1.f;
			require( frames > 0 && frames < 100000 && duration > 0 && std::isfinite( duration ) );
			offsets = j.at( "m_compressedPoseOffsets" ).get<std::vector<uint32_t>>( );
			require( offsets.size( ) == frames );
			require( j.at( "m_compressedPoseData" ).is_binary( ) );
			auto& blob = j.at( "m_compressedPoseData" ).get_binary( );
			poses.assign( blob.begin( ), blob.end( ) );
			for ( const auto& config : j.at( "m_trackCompressionSettings" ) )
			{
				track t;
				t.rotation_static = config.at( "m_bIsRotationStatic" );
				t.translation_static = config.at( "m_bIsTranslationStatic" );
				t.scale_static = config.at( "m_bIsScaleStatic" );
				for ( int i = 0; i < 4; ++i )
				{
					( &t.constant.rotation.x )[ i ] = config.at( "m_constantRotation" ).at( i ).get<float>( );
				}
				int i = 0;
				for ( auto name : { "m_translationRangeX", "m_translationRangeY", "m_translationRangeZ" } )
				{
					auto& range = config.at( name );
					( &t.constant.position.x )[ i ] = range.at( "m_flRangeStart" ).get<float>( );
					( &t.range.x )[ i++ ] = range.at( "m_flRangeLength" ).get<float>( );
				}
				t.constant.scale = config.at( "m_scaleRange" ).at( "m_flRangeStart" );
				t.scale_range = config.at( "m_scaleRange" ).at( "m_flRangeLength" );
				tracks.push_back( t );
			}
			require( tracks.size( ) <= 512 );
			for ( const auto& secondary : j.value( "m_secondaryAnimations", json::array( ) ) )
			{
				auto skeleton = secondary.value( "m_skeleton", std::string{ } );
				if ( !weapon && skeleton.find( "/weapons/" ) != std::string::npos )
				{
					weapon = std::make_shared<clip>( secondary );
					weapon_skeleton = skeleton;
				}
			}
		}
		std::vector<transform> frame( unsigned index ) const
		{
			require( index < frames );
			size_t offset = size_t( offsets[ index ] ) * 2;
			auto read = [ & ]( ) {
				auto n = model_thumbnail::at<uint16_t>( poses, offset );
				offset += 2;
				return n;
			};
			std::vector<transform> result;
			result.reserve( tracks.size( ) );
			for ( auto& config : tracks )
			{
				auto t = config.constant;
				if ( !config.rotation_static )
				{
					auto a = read( ), b = read( ), c = read( );
					float values[ 4 ]{ ( a & 32767 ) * ( 1.41421356237f / 32767 ) - .70710678118f,
									   ( b & 32767 ) * ( 1.41421356237f / 32767 ) - .70710678118f,
									   c * ( 1.41421356237f / 32767 ) - .70710678118f, 0 };
					values[ 3 ] = std::sqrt( std::max( 0.f, 1 - values[ 0 ] * values[ 0 ] - values[ 1 ] * values[ 1 ] -
																values[ 2 ] * values[ 2 ] ) );
					unsigned largest = ( ( a >> 14 ) & 2 ) | ( b >> 15 ), next = 0;
					for ( unsigned k = 0; k < 4; ++k )
					{
						( &t.rotation.x )[ k ] = values[ k == largest ? 3 : next++ ];
					}
				}
				if ( !config.translation_static )
				{
					for ( int k = 0; k < 3; ++k )
					{
						( &t.position.x )[ k ] += read( ) / 65535.f * ( &config.range.x )[ k ];
					}
				}
				if ( !config.scale_static )
				{
					t.scale += read( ) / 65535.f * config.scale_range;
				}
				result.push_back( t );
			}
			return result;
		}
		std::vector<XMFLOAT4X4> sample( const rig& skeleton, float time ) const
		{
			require( tracks.size( ) == skeleton.names.size( ) );
			float f = std::clamp( time / duration, 0.f, 1.f ) * ( frames - 1 );
			auto i = unsigned( f ), next = std::min( i + 1, frames - 1 );
			float fraction = f - i;
			auto a = frame( i ), b = frame( next );
			std::vector<XMFLOAT4X4> result( a.size( ) );
			for ( auto k : skeleton.order )
			{
				transform t;
				XMStoreFloat3( &t.position, XMVectorLerp( XMLoadFloat3( &a[ k ].position ),
														  XMLoadFloat3( &b[ k ].position ), fraction ) );
				XMStoreFloat4( &t.rotation, XMQuaternionSlerp( XMLoadFloat4( &a[ k ].rotation ),
															   XMLoadFloat4( &b[ k ].rotation ), fraction ) );
				t.scale = a[ k ].scale + ( b[ k ].scale - a[ k ].scale ) * fraction;
				auto m = matrix( t );
				if ( skeleton.parents[ k ] >= 0 )
				{
					m = m * load( result[ skeleton.parents[ k ] ] );
				}
				result[ k ] = store( m );
			}
			return result;
		}
	};
	inline std::shared_ptr<const std::array<model_thumbnail::image, 2>> shared_effects( const std::filesystem::path& root )
	{
		static std::mutex mutex;
		static std::unordered_map<std::string, std::shared_ptr<const std::array<model_thumbnail::image, 2>>> cache;
		std::lock_guard lock(mutex);
		const auto key=root.generic_string();
		if (const auto found=cache.find(key); found!=cache.end()) return found->second;
		auto effects=std::make_shared<const std::array<model_thumbnail::image, 2>>(std::array{
			model_thumbnail::texture(root,"materials/dev/water_waves.vtex","$texture",512),
			model_thumbnail::texture(root,"materials/particle/electrical/electrical_cracks.vtex","$texture",512)});
		cache.emplace(key,effects);
		return effects;
	}
	struct library {
		std::filesystem::path directory;
		rig character, weapon;
		clip walk, idle;
		std::vector<model_thumbnail::part> revolver;
		std::shared_ptr<const std::array<model_thumbnail::image, 2>> effects;
		explicit library( const std::filesystem::path& root )
			: directory( root ),
			  character( rig::nm( data( root, "animation/skeletons/characters/worldmodel.vnmskel" ) ) ),
			  weapon( rig::nm( data( root, "animation/skeletons/weapons/revolver.vnmskel" ) ) ),
			  walk( data( root, "animation/anims/ui_anims/main_menu/ct/ct_main_menu_revolver_walkup.vnmclip" ) ),
			  idle( data( root, "animation/anims/ui_anims/main_menu/ct/ct_main_menu_revolver_idle.vnmclip" ) ),
			  revolver( model_thumbnail::mesh( root, "weapons/models/revolver/weapon_pist_revolver.vmdl" ) )
		{
			require( walk.weapon && idle.weapon );
			effects = shared_effects(root);
		}
		library( const std::filesystem::path& root, const rig& character_rig, const rig& weapon_rig,
				 const clip& viewmodel_idle )
			: directory( root ), character( character_rig ), weapon( weapon_rig ),
			  walk( viewmodel_idle ), idle( viewmodel_idle )
		{
			effects = shared_effects(root);
		}
		const clip& animation( float& time ) const
		{
			if ( time < walk.duration )
			{
				return walk;
			}
			time = std::fmod( std::max( 0.f, time - walk.duration ), idle.duration );
			return idle;
		}
	};

	struct menu_sequence {
		clip walk, idle;
		rig walk_weapon, idle_weapon;
		menu_sequence( const std::filesystem::path& root, const std::string& walk_name, const std::string& idle_name )
			: walk( data( root, "animation/anims/ui_anims/main_menu/ct/ct_main_menu_" + walk_name + ".vnmclip" ) ),
			  idle( data( root, "animation/anims/ui_anims/main_menu/ct/ct_main_menu_" + idle_name + ".vnmclip" ) )
		{
			if ( walk.weapon )
			{
				walk_weapon = rig::nm( data( root, walk.weapon_skeleton ) );
			}
			if ( idle.weapon )
			{
				idle_weapon = rig::nm( data( root, idle.weapon_skeleton ) );
			}
		}
		const clip& animation( float& time ) const
		{
			if ( time < walk.duration )
			{
				return walk;
			}
			time = std::fmod( std::max( 0.f, time - walk.duration ), idle.duration );
			return idle;
		}
	};
	inline std::shared_ptr<const menu_sequence> weapon_sequence( const std::filesystem::path& root,
																 const std::string& path )
	{
		std::string family = "pistol01", walk, idle;
		auto has = [ & ]( const char* s ) { return path.find( s ) != std::string::npos; };
		if ( has( "awp" ) )
		{
			family = "rifle_awp";
		}
		else if ( has( "ssg08" ) )
		{
			family = "rifle_ssg08";
		}
		else if ( has( "scar20" ) || has( "g3sg1" ) )
		{
			family = "rifle_scar";
		}
		else if ( has( "revolver" ) )
		{
			family = "revolver";
		}
		else if ( has( "knife" ) )
		{
			family = has( "push" ) ? "pushknife" : "knife";
		}
		else if ( has( "elite" ) )
		{
			family = "elite";
		}
		else if ( has( "m249" ) )
		{
			family = "m249";
		}
		else if ( has( "negev" ) )
		{
			family = "negev";
		}
		else if ( has( "nova" ) )
		{
			family = "nova";
		}
		else if ( has( "xm1014" ) )
		{
			family = "xm1014";
		}
		else if ( has( "mag7" ) || has( "sawedoff" ) )
		{
			family = "mag7";
		}
		else if ( has( "p90" ) || has( "bizon" ) )
		{
			family = "p90";
		}
		else if ( has( "mp7" ) || has( "mp5" ) || has( "mp9" ) || has( "mac10" ) || has( "ump" ) )
		{
			family = "mp7";
		}
		else if ( has( "famas" ) || has( "galil" ) )
		{
			family = "famas";
		}
		else if ( has( "aug" ) || has( "sg556" ) )
		{
			walk = "rifle_walkup_handrepo_aug";
			idle = "rifle_idle_handrepo_aug";
		}
		else if ( has( "ak47" ) || has( "m4a" ) )
		{
			walk = "rifle_walkup_handrepo_m4";
			idle = "rifle_idle_handrepo_m4";
		}
		if ( walk.empty( ) )
		{
			walk = family + "_walkup";
			idle = family + "_idle";
		}
		if ( has( "deagle" ) )
		{
			walk = "deagle_walkup_alt";
		}
		static std::mutex mutex;
		static std::unordered_map<std::string, std::shared_ptr<const menu_sequence>> cache;
		std::lock_guard lock( mutex );
		auto key = root.generic_string( ) + walk + idle;
		auto found = cache.find( key );
		if ( found != cache.end( ) )
		{
			return found->second;
		}
		auto loaded = std::make_shared<const menu_sequence>( root, walk, idle );
		cache.emplace( key, loaded );
		return loaded;
	}
	inline XMMATRIX inverse_bind( const model_thumbnail::bone& b );
	struct actor {
		std::vector<model_thumbnail::part> parts;
		rig skeleton;
		std::vector<int> drivers;
		std::vector<XMFLOAT4X4> driver_corrections;
		uint64_t animation_signature{ };
		bool weapon_compatible{ };
		float front_x{ 1 }, front_y{ }, height{ 72 }, ground{ }, view_height{ 100 };
		XMFLOAT3 center{ };
		int right_hand{ -1 };
		actor( const std::filesystem::path& root, const std::string& path, const library& animations )
			: parts( model_thumbnail::mesh( root, path ) ), skeleton( rig::model( parts.front( ).model_skeleton ) )
		{

			for ( auto& part : parts )
			{
				part.model_skeleton = nullptr;
			}
			front_x = parts.front( ).front_x;
			front_y = parts.front( ).front_y;
			float minz = 1e30f, maxz = -1e30f;
			for ( auto& p : parts )
			{
				if ( !p.color.translucent || p.vertices.size( ) > 256 )
				{
					for ( auto& v : p.vertices )
					{
						minz = std::min( minz, v.z );
						maxz = std::max( maxz, v.z );
					}
				}
			}
			if ( maxz <= minz )
			{
				for ( auto& p : parts )
				{
					for ( auto& v : p.vertices )
					{
						minz = std::min( minz, v.z );
						maxz = std::max( maxz, v.z );
					}
				}
			}
			require( std::isfinite( minz ) && maxz - minz > 1 );
			ground = minz;
			height = maxz - minz;
			drivers.reserve( skeleton.names.size( ) );
			for ( const auto& name : skeleton.names )
			{
				auto mapped = animations.character.lookup.find( driver( name, animations.character ) );
				drivers.push_back( mapped == animations.character.lookup.end( ) ? -1 : int( mapped->second ) );
			}

			for ( size_t i = 0; i < drivers.size( ); ++i )
			{
				auto correction = XMMatrixIdentity( );
				if ( drivers[ i ] >= 0 )
				{
					correction =
						rotation( load( skeleton.bind[ i ] ) ) *
						XMMatrixInverse( nullptr, rotation( load( animations.character.bind[ drivers[ i ] ] ) ) );
				}
				driver_corrections.push_back( store( correction ) );
			}

			for ( auto segment : { std::pair{ "clavicle_l", "arm_upper_l" },
								   { "arm_upper_l", "arm_lower_l" },
								   { "arm_lower_l", "hand_l" },
								   std::pair{ "clavicle_r", "arm_upper_r" },
								   { "arm_upper_r", "arm_lower_r" },
								   { "arm_lower_r", "hand_r" },
								   { "leg_upper_l", "leg_lower_l" },
								   { "leg_lower_l", "ankle_l" },
								   { "leg_upper_r", "leg_lower_r" },
								   { "leg_lower_r", "ankle_r" } } )
			{
				auto from = animations.character.lookup.find( segment.first ),
					 to = animations.character.lookup.find( segment.second );
				if ( from == animations.character.lookup.end( ) || to == animations.character.lookup.end( ) )
				{
					continue;
				}
				for ( size_t i = 0; i < drivers.size( ); ++i )
				{
					if ( drivers[ i ] == int( from->second ) )
					{
						size_t child = skeleton.names.size( );
						for ( auto j : skeleton.order )
						{
							if ( drivers[ j ] == int( to->second ) )
							{
								auto parent = skeleton.parents[ j ];
								while ( parent >= 0 && size_t( parent ) != i )
								{
									parent = skeleton.parents[ parent ];
								}
								if ( parent >= 0 )
								{
									child = j;
									break;
								}
							}
						}
						if ( child == skeleton.names.size( ) )
						{
							continue;
						}
						auto source_bind = rotation( load( animations.character.bind[ from->second ] ) );
						auto relative = XMVector3TransformNormal(
							XMVectorSubtract( load( skeleton.bind[ child ] ).r[ 3 ],
											  load( skeleton.bind[ i ] ).r[ 3 ] ),
							XMMatrixInverse( nullptr, rotation( load( skeleton.bind[ i ] ) ) ) );
						auto current =
							XMVector3TransformNormal( relative, load( driver_corrections[ i ] ) * source_bind );
						auto desired = XMVectorSubtract( load( animations.character.bind[ to->second ] ).r[ 3 ],
														 load( animations.character.bind[ from->second ] ).r[ 3 ] );
						if ( XMVectorGetX( XMVector3LengthSq( current ) ) < 1e-8f ||
							 XMVectorGetX( XMVector3LengthSq( desired ) ) < 1e-8f )
						{
							continue;
						}
						current = XMVector3Normalize( current );
						desired = XMVector3Normalize( desired );
						float dot = std::clamp( XMVectorGetX( XMVector3Dot( current, desired ) ), -1.f, 1.f );
						auto axis = XMVector3Cross( current, desired );
						if ( dot < -.9999f )
						{
							axis = XMVector3Orthogonal( current );
						}
						auto swing =
							dot > .9999f ? XMMatrixIdentity( ) : XMMatrixRotationAxis( axis, std::acos( dot ) );
						driver_corrections[ i ] = store( load( driver_corrections[ i ] ) * source_bind * swing *
														 XMMatrixInverse( nullptr, source_bind ) );
					}
				}
			}

			auto descendant = [ & ]( size_t ancestor, const std::string& name ) {
				for ( auto j : skeleton.order )
				{
					if ( drivers[ j ] >= 0 && canonical( animations.character.names[ drivers[ j ] ] ) == name )
					{
						auto parent = skeleton.parents[ j ];
						while ( parent >= 0 && size_t( parent ) != ancestor )
						{
							parent = skeleton.parents[ parent ];
						}
						if ( parent >= 0 )
						{
							return int( j );
						}
					}
				}
				return -1;
			};
			auto frame = []( FXMVECTOR forward, FXMVECTOR normal, FXMMATRIX bone ) {
				auto inverse = XMMatrixInverse( nullptr, rotation( bone ) );
				auto f = XMVector3Normalize( XMVector3TransformNormal( forward, inverse ) );
				auto side = XMVector3Normalize( XMVector3Cross( XMVector3TransformNormal( normal, inverse ), f ) );
				auto up = XMVector3Normalize( XMVector3Cross( f, side ) );
				return XMMATRIX( XMVectorSetW( f, 0 ), XMVectorSetW( side, 0 ), XMVectorSetW( up, 0 ),
								 XMVectorSet( 0, 0, 0, 1 ) );
			};
			for ( size_t i = 0; i < drivers.size( ); ++i )
			{
				if ( drivers[ i ] < 0 )
				{
					continue;
				}
				auto name = canonical( animations.character.names[ drivers[ i ] ] );
				if ( name != "hand_l" && name != "hand_r" && !name.starts_with( "finger_" ) )
				{
					continue;
				}
				auto h = int( i );
				while ( h >= 0 && ( drivers[ h ] < 0 ||
									!canonical( animations.character.names[ drivers[ h ] ] ).starts_with( "hand_" ) ) )
				{
					h = skeleton.parents[ h ];
				}
				if ( h < 0 )
				{
					continue;
				}
				auto hand_name = canonical( animations.character.names[ drivers[ h ] ] );
				auto side = hand_name.ends_with( "_r" ) ? "_r" : "_l";
				int middle = descendant( h, std::string( "finger_middle_0" ) + side ),
					index = descendant( h, std::string( "finger_index_0" ) + side ),
					pinky = descendant( h, std::string( "finger_pinky_0" ) + side );
				auto sm = animations.character.lookup.find( std::string( "finger_middle_0" ) + side ),
					 si = animations.character.lookup.find( std::string( "finger_index_0" ) + side ),
					 sp = animations.character.lookup.find( std::string( "finger_pinky_0" ) + side );
				if ( middle < 0 || index < 0 || pinky < 0 || sm == animations.character.lookup.end( ) ||
					 si == animations.character.lookup.end( ) || sp == animations.character.lookup.end( ) )
				{
					continue;
				}
				auto model_forward =
					XMVectorSubtract( load( skeleton.bind[ middle ] ).r[ 3 ], load( skeleton.bind[ h ] ).r[ 3 ] );
				auto source_forward = XMVectorSubtract( load( animations.character.bind[ sm->second ] ).r[ 3 ],
														load( animations.character.bind[ drivers[ h ] ] ).r[ 3 ] );
				auto model_normal =
					XMVector3Cross( model_forward, XMVectorSubtract( load( skeleton.bind[ index ] ).r[ 3 ],
																	 load( skeleton.bind[ pinky ] ).r[ 3 ] ) );
				auto source_normal = XMVector3Cross(
					source_forward, XMVectorSubtract( load( animations.character.bind[ si->second ] ).r[ 3 ],
													  load( animations.character.bind[ sp->second ] ).r[ 3 ] ) );
				if ( name.starts_with( "finger_" ) )
				{
					auto s = size_t( drivers[ i ] );
					int child = -1;
					for ( size_t j = 0; j < animations.character.parents.size( ); ++j )
					{
						if ( animations.character.parents[ j ] == int( s ) )
						{
							child = int( j );
							break;
						}
					}
					auto next = child >= 0 ? descendant( i, canonical( animations.character.names[ child ] ) ) : -1;
					if ( next >= 0 )
					{
						model_forward =
							XMVectorSubtract( load( skeleton.bind[ next ] ).r[ 3 ], load( skeleton.bind[ i ] ).r[ 3 ] );
						source_forward = XMVectorSubtract( load( animations.character.bind[ child ] ).r[ 3 ],
														   load( animations.character.bind[ s ] ).r[ 3 ] );
					}
					else if ( skeleton.parents[ i ] >= 0 && animations.character.parents[ s ] >= 0 )
					{
						model_forward = XMVectorSubtract( load( skeleton.bind[ i ] ).r[ 3 ],
														  load( skeleton.bind[ skeleton.parents[ i ] ] ).r[ 3 ] );
						source_forward = XMVectorSubtract(
							load( animations.character.bind[ s ] ).r[ 3 ],
							load( animations.character.bind[ animations.character.parents[ s ] ] ).r[ 3 ] );
					}
				}
				if ( XMVectorGetX( XMVector3LengthSq( XMVector3Cross( model_normal, model_forward ) ) ) < 1e-8f ||
					 XMVectorGetX( XMVector3LengthSq( XMVector3Cross( source_normal, source_forward ) ) ) < 1e-8f )
				{
					continue;
				}
				auto model_frame = frame( model_forward, model_normal, load( skeleton.bind[ i ] ) );
				auto source_frame =
					frame( source_forward, source_normal, load( animations.character.bind[ drivers[ i ] ] ) );
				driver_corrections[ i ] = store( XMMatrixInverse( nullptr, model_frame ) * source_frame );
			}
			auto hand = skeleton.lookup.find( "hand_r" );
			if ( hand != skeleton.lookup.end( ) )
			{
				right_hand = int( hand->second );
			}
			std::unordered_map<size_t, float> hand_weights;
			bool weighted_upper_arm = false, weighted_lower_arm = false;
			for ( const auto& p : parts )
			{
				for ( const auto& v : p.vertices )
				{
					for ( unsigned k = 0; k < 4; ++k )
					{
						if ( v.weights[ k ] > 0 && !p.bones.empty( ) )
						{
							const auto& b = p.bones[ v.bones[ k ] ];
							auto mapped = driver( b.name, animations.character );
							weighted_upper_arm |= mapped == "arm_upper_r";
							weighted_lower_arm |= mapped == "arm_lower_r";
							if ( mapped == "hand_r" )
							{
								auto i = skeleton.lookup.find( canonical( b.name ) );
								if ( i != skeleton.lookup.end( ) )
								{
									hand_weights[ i->second ] += v.weights[ k ];
								}
							}
						}
					}
				}
			}
			float best = 0;
			for ( auto& [ index, weight ] : hand_weights )
			{
				if ( weight > best )
				{
					best = weight;
					right_hand = int( index );
				}
			}

			weapon_compatible = best > 0 && weighted_upper_arm && weighted_lower_arm;

			unsigned bit = 0;
			for ( const char* core : { "pelvis", "spine_0", "spine_3", "neck_0", "head_0", "arm_upper_l", "arm_lower_l",
									   "hand_l", "arm_upper_r", "arm_lower_r", "hand_r", "leg_upper_l", "leg_lower_l",
									   "ankle_l", "leg_upper_r", "leg_lower_r", "ankle_r" } )
			{
				auto found = animations.character.lookup.find( core );
				if ( found != animations.character.lookup.end( ) &&
					 std::find( drivers.begin( ), drivers.end( ), int( found->second ) ) != drivers.end( ) )
				{
					animation_signature |= uint64_t( 1 ) << bit;
				}
				++bit;
			}
			auto source = animations.idle.sample( animations.character, .5f );
			auto posed = pose( animations, source );
			auto eye = skeleton.lookup.find( "eye_target" ), head = skeleton.lookup.find( "head_0" );
			if ( eye != skeleton.lookup.end( ) && head != skeleton.lookup.end( ) )
			{
				auto neutral = pose( animations, animations.character.bind );
				auto d =
					XMVectorSubtract( load( neutral[ eye->second ] ).r[ 3 ], load( neutral[ head->second ] ).r[ 3 ] );
				float x = XMVectorGetX( d ), y = XMVectorGetY( d ), length = std::hypot( x, y );
				if ( std::isfinite( length ) && length > 1e-4f )
				{
					front_x = x / length;
					front_y = y / length;
				}
			}
			const float fx = front_x * .9797959f - front_y * .2f, fy = front_y * .9797959f + front_x * .2f;
			float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f, minscreen = 1e30f, maxscreen = -1e30f;
			minz = 1e30f;
			maxz = -1e30f;

			for ( auto& p : parts )
			{
				std::vector<XMFLOAT4X4> matrices;
				for ( auto& b : p.bones )
				{
					auto index = skeleton.lookup.find( canonical( b.name ) );
					matrices.push_back( store( index == skeleton.lookup.end( )
												   ? XMMatrixIdentity( )
												   : inverse_bind( b ) * load( posed[ index->second ] ) ) );
				}
				for ( auto& v : p.vertices )
				{
					auto point = XMVectorZero( );
					for ( unsigned k = 0; k < 4; ++k )
					{
						if ( v.weights[ k ] > 0 )
						{
							auto original = XMVectorSet( v.x, v.y, v.z, 1 );
							auto transformed =
								matrices.empty( )
									? original
									: XMVector3TransformCoord( original, load( matrices[ v.bones[ k ] ] ) );
							point = XMVectorAdd( point, XMVectorScale( transformed, v.weights[ k ] ) );
						}
					}
					float x = XMVectorGetX( point ), y = XMVectorGetY( point ), z = XMVectorGetZ( point );
					require( std::isfinite( x ) && std::isfinite( y ) && std::isfinite( z ) );
					minx = std::min( minx, x );
					maxx = std::max( maxx, x );
					miny = std::min( miny, y );
					maxy = std::max( maxy, y );
					minz = std::min( minz, z );
					maxz = std::max( maxz, z );
					float screen = -fy * x + fx * y;
					minscreen = std::min( minscreen, screen );
					maxscreen = std::max( maxscreen, screen );
				}
				p.front_x = front_x;
				p.front_y = front_y;
			}
			require( maxz > minz && maxscreen > minscreen );
			center = { ( minx + maxx ) * .5f, ( miny + maxy ) * .5f, ( minz + maxz ) * .5f };
			const float horiz_span = std::hypot( maxx - minx, maxy - miny );
			view_height = std::max( ( maxz - minz ) * 1.18f, std::max( maxscreen - minscreen, horiz_span ) * 1.18f / .75f );
		}

		std::vector<XMFLOAT4X4> pose( const library& library, const std::vector<XMFLOAT4X4>& source ) const
		{
			std::vector<XMFLOAT4X4> result( skeleton.names.size( ) );
			float ratio = std::clamp( height / 72.f, .2f, 3.f );

			for ( auto i : skeleton.order )
			{
				auto bind = load( skeleton.bind[ i ] );
				auto local = matrix( skeleton.local[ i ] );
				auto parent = skeleton.parents[ i ];
				XMMATRIX posed = parent >= 0 ? local * load( result[ parent ] ) : local;
				if ( drivers[ i ] >= 0 )
				{
					size_t s = drivers[ i ];
					auto target = load( driver_corrections[ i ] ) * rotation( load( source[ s ] ) );
					target.r[ 3 ] = posed.r[ 3 ];
					if ( library.character.names[ s ] == "root_motion" )
					{
						target = load( source[ s ] );
					}
					else if ( library.character.names[ s ] == "pelvis" )
					{
						auto shift =
							XMVectorSubtract( load( source[ s ] ).r[ 3 ], load( library.character.bind[ s ] ).r[ 3 ] );
						shift = XMVectorScale( shift, ratio );
						shift = XMVectorSetW( shift, 0 );
						target.r[ 3 ] = XMVectorAdd( bind.r[ 3 ], shift );
					}
					posed = target;
				}
				result[ i ] = store( posed );
			}
			return result;
		}
	};
	inline std::shared_ptr<const library> shared_library( const std::filesystem::path& root,
														  std::string* error = nullptr )
	{
		static std::mutex mutex;
		static std::shared_ptr<const library> cached;
		static bool attempted = false;
		static std::string failure;
		std::lock_guard lock( mutex );
		if ( !attempted )
		{
			attempted = true;
			try
			{
				cached = std::make_shared<library>( root );
			}
			catch ( const std::exception& e )
			{
				failure = e.what( );
			}
			catch ( ... )
			{
				failure = "lobby animation decoding failed";
			}
		}
		if ( error )
		{
			*error = failure;
		}
		return cached;
	}
	inline XMMATRIX inverse_bind( const model_thumbnail::bone& b )
	{
		XMFLOAT4X4 m{ };
		for ( int r = 0; r < 3; ++r )
		{
			for ( int c = 0; c < 4; ++c )
			{
				m.m[ c ][ r ] = b.inverse_bind[ r * 4 + c ];
			}
		}
		m._44 = 1;
		return load( m );
	}
	inline size_t memory_cost( const actor& model )
	{
		size_t cost = 0;
		for ( const auto& p : model.parts )
		{
			cost += p.vertices.capacity( ) * sizeof( model_thumbnail::vertex ) +
					p.indices.capacity( ) * sizeof( unsigned ) + p.color.rgba.capacity( ) + p.normal.rgba.capacity( ) +
					p.ao.rgba.capacity( ) + p.metalness.rgba.capacity( ) +
					p.bones.capacity( ) * sizeof( model_thumbnail::bone );
		}
		return cost;
	}

	inline std::shared_ptr<const actor> shared_actor( const std::filesystem::path& root, const std::string& path,
													  const library& assets )
	{
		struct entry {
			std::shared_ptr<const actor> model;
			uint64_t used{ };
			size_t bytes{ };
		};
		static std::mutex mutex;
		static std::unordered_map<std::string, entry> cache;
		static uint64_t clock{ };
		std::lock_guard lock( mutex );
		auto key = root.generic_string( ) + "/" + path;
		auto found = cache.find( key );
		if ( found != cache.end( ) )
		{
			found->second.used = ++clock;
			return found->second.model;
		}
		auto model = std::make_shared<const actor>( root, path, assets );
		cache.emplace( key, entry{ model, ++clock, memory_cost( *model ) } );
		size_t bytes = 0;
		for ( const auto& [ name, e ] : cache )
		{
			bytes += e.bytes;
		}
		while ( cache.size( ) > 16 || ( bytes > 96 * 1024 * 1024 && cache.size( ) > 1 ) )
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
		return model;
	}
	inline std::array<XMFLOAT4X4, model_thumbnail::max_skin_bones> skin( const model_thumbnail::part& part,
																		 const rig& rig,
																		 const std::vector<XMFLOAT4X4>& pose,
																		 FXMMATRIX attachment = XMMatrixIdentity( ) )
	{
		std::array<XMFLOAT4X4, model_thumbnail::max_skin_bones> result;
		for ( auto& m : result )
		{
			m = store( attachment );
		}
		for ( size_t i = 0; i < part.bones.size( ); ++i )
		{
			auto name = canonical( part.bones[ i ].name );
			auto mapped = rig.lookup.find( name );
			if ( mapped != rig.lookup.end( ) )
			{
				result[ i ] = store( inverse_bind( part.bones[ i ] ) * load( pose[ mapped->second ] ) * attachment );
			}
		}
		return result;
	}
	inline bytes thumbnail( const std::filesystem::path& root, const std::string& path, bool inspection = false )
	{
		auto animations = shared_library( root );
		if ( !animations )
		{
			return model_thumbnail::load( root, path, inspection );
		}
		try
		{
			auto model = shared_actor( root, path, *animations );
			std::vector<model_thumbnail::part> parts;
			parts.reserve( model->parts.size( ) );

			for ( const auto& source : model->parts )
			{
				model_thumbnail::part part;
				part.vertices = source.vertices;
				part.indices = source.indices;
				part.color = source.color;
				part.bones = source.bones;
				part.front_x = source.front_x;
				part.front_y = source.front_y;
				parts.push_back( std::move( part ) );
			}
			auto source = animations->idle.sample( animations->character, .5f );
			auto pose = model->pose( *animations, source );
			for ( auto& p : parts )
			{
				auto matrices = skin( p, model->skeleton, pose );
				for ( auto& v : p.vertices )
				{
					auto original = XMVectorSet( v.x, v.y, v.z, 1 );
					auto posed = XMVectorZero( );
					for ( int k = 0; k < 4; ++k )
					{
						if ( v.weights[ k ] > 0 )
						{
							posed = XMVectorAdd( posed, XMVectorScale( XMVector3TransformCoord(
																		   original, load( matrices[ v.bones[ k ] ] ) ),
																	   v.weights[ k ] ) );
						}
					}
					v.x = XMVectorGetX( posed );
					v.y = XMVectorGetY( posed );
					v.z = XMVectorGetZ( posed );
				}
			}
			return model_thumbnail::render( std::move( parts ),
											inspection ? model_thumbnail::inspect_width : model_thumbnail::width,
											inspection ? model_thumbnail::inspect_height : model_thumbnail::height );
		}
		catch ( ... )
		{
			return model_thumbnail::load( root, path, inspection );
		}
	}
} // namespace model_animation
