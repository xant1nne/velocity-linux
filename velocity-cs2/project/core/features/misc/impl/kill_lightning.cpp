#include <core/features/misc/kill_lightning.hpp>
#include <core/features/esp/visuals.hpp>
#include <external/xdraw/xdraw.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <random>
#include <numbers>

namespace features::misc::kill_lightning {
	// Subdivide once per strike. The return strokes follow the same ionized path.
	strike::strike( math::vector3 target, float start, std::uint32_t owner, std::uint32_t seed, clock::time_point frame )
		: time( start ), started( frame ), pawn( owner )
	{
		std::minstd_rand rng( std::bit_cast<std::uint32_t>( start ) ^ ( seed * 2654435761u ) ^ std::uint32_t( frame.time_since_epoch( ).count( ) ) );
		auto noise = [ & ] { return std::uniform_real_distribution<float>( -1.f, 1.f )( rng ); };
		auto split = [ & ]( auto& path, math::vector3 from, math::vector3 to, float roughness ) {
			path.front( ) = from;
			path.back( ) = to;
			for ( auto step = path.size( ) - 1; step > 1; step /= 2 )
			{
				for ( std::size_t i = 0; i + step < path.size( ); i += step )
				{
					const math::vector3 jitter{ noise( ), noise( ), .38f * noise( ) };
					path[ i + step / 2 ] = ( path[ i ] + path[ i + step ] ) * .5f + jitter * roughness;
				}
				roughness *= .58f;
			}
		};

		split( channel, target, target + math::vector3{ 180.f * noise( ), 180.f * noise( ), 1024.f }, 123.f );
		for ( std::size_t i = 0; i < forks.size( ); ++i )
		{
			auto& branch = forks[ i ];
			branch.root = 7 + i * 10 + rng( ) % 6;
			branch.junction = 5 + rng( ) % 6;
			const auto root = channel[ branch.root ];
			const float angle = i * 2.4f + noise( );
			const float length = std::min( ( root.z - target.z ) * .86f, 142.f + noise( ) * 65.f );
			const math::vector3 dir{ std::cos( angle ), std::sin( angle ), -.68f + noise( ) * .25f };
			split( branch.path, root, root + dir * length, .22f * length );
			const auto junction = branch.path[ branch.junction ];
			const math::vector3 side{ -dir.y, dir.x, -.58f };
			split( branch.twig, junction, junction + ( dir * .25f + side * .34f ) * length, .09f * length );
		}
		for ( auto& velocity : sparks )
		{
			const float angle = noise( ) * 3.141593f, speed = 96.f + noise( ) * 68.f;
			velocity = { std::cos( angle ) * speed, std::sin( angle ) * speed, 109.f + noise( ) * 64.f };
		}
	}

	void strike::draw( xdraw::draw_list& list, float age, xdraw::color tint, float ring_radius, bool sky ) const
	{
		if ( age < 0.f || age >= lifetime || !tint.a ) return;
		const auto& camera = velocity::game::visual_camera;
		const auto contact = camera.project_full( channel.front( ) );
		if ( !contact.on_screen ) return;

		// Channel indices run from target to sky. Slow the last steps of the descending leader.
		const float t = age - contact_delay;
		const auto bright = []( std::uint8_t channel ) { return std::uint8_t( 172 + channel * 83 / 255 ); };
		const xdraw::color hot{ bright( tint.r ), bright( tint.g ), bright( tint.b ) };
		const float tip = std::pow( std::max( 0.f, -t / contact_delay ), 1.65f ) * ( channel.size( ) - 1 );
		const float pulse = t < .112f ? 0.f : .78f * std::exp( -( t - .112f ) * 19.f );
		const float light = t < 0.f ? .58f : std::min( 1.f, std::exp( -t * 21.f ) + pulse + .24f * std::exp( -t * 6.f ) );
		const float alpha = tint.a * light * std::min( 1.f, ( lifetime - age ) * 9.f );
		const auto [ width, height ] = xdraw::viewport_size( );
		const float scale = std::clamp( height * .58f / contact.w, .62f, 2.2f );
		auto& glow = xdraw::get_glow( );
		auto valid = [ & ]( const math::vector2& p ) {
			return velocity::game::camera_frame::projection_valid( p ) &&
				   std::abs( p.x ) < 3.f * width && std::abs( p.y ) < 3.f * height;
		};

		auto draw_path = [ & ]<std::size_t N>( const std::array<math::vector3, N>& path, float weight, float power,
												float first, float last ) {
			if ( power * alpha < 1.f || last <= first ) return;
			std::array<float, 2 * N> xy;
			std::array<xdraw::color, N> core;
			std::size_t count = 0;
			const auto end = std::min( N - 1, std::size_t( std::ceil( last ) ) );
			for ( std::size_t i = std::size_t( first ); i <= end; ++i )
			{
				// Interpolate the advancing tip for smooth motion even on short branches.
				const float u = std::clamp( float( i ), first, last );
				const auto j = std::min( N - 2, std::size_t( u ) );
				const auto p = camera.project( path[ j ] + ( path[ j + 1 ] - path[ j ] ) * ( u - j ) );
				if ( !valid( p ) ) break;
				xy[ 2 * count ] = p.x;
				xy[ 2 * count + 1 ] = p.y;
				const float fade = weight < 1.f ? 1.f - u / ( N - 1 ) : 1.f;
				core[ count++ ] = hot.alpha( std::uint8_t( alpha * power * fade ) );
			}
			if ( count < 2 ) return;
			const std::span<const float> points{ xy.data( ), count * 2 };
			const float size = weight * scale;
			glow.polyline( points, tint.alpha( std::uint8_t( alpha * power * .72f ) ), false, size * 9.f );
			list.polyline( points, tint.alpha( std::uint8_t( alpha * power * .65f ) ), false, size * 4.f );
			list.polyline_gradient( points, { core.data( ), count }, false, std::max( .65f, size * 1.65f ) );
		};

		const float branch_light = .85f * std::exp( -std::max( t, 0.f ) * 9.f );
		for ( const auto& branch : forks )
		{
			const float travel = ( branch.root - tip ) * 1.35f + std::max( t, 0.f ) * 440.f;
			if ( travel <= 0.f ) continue;
			draw_path( branch.twig, .26f, branch_light * .6f, 0.f, travel - branch.junction );
			draw_path( branch.path, .48f, branch_light, 0.f, travel );
		}
		draw_path( channel, 1.f, 1.f, tip, channel.size( ) - 1 );
		if ( t < 0.f ) return;

		// A bright return stroke races upward through the existing channel.
		const float stroke = t < .112f ? t : t - .112f;
		if ( stroke < .044f )
		{
			const float head = stroke * ( channel.size( ) - 1 ) / .032f;
			draw_path( channel, 1.65f, .9f, std::max( 0.f, head - 48.f ), head );
		}
		if ( sky ) return;

		// Project each point on the horizontal plane at the victim's feet.
		// The ring expands from contact and keeps its perspective as the camera moves.
		if ( std::isfinite( ring_radius ) && ring_radius > 0.f )
		{
			const float u = std::clamp( t / ( lifetime - contact_delay ), 0.f, 1.f );
			const float fade = tint.a * ( 1.f - u ) * ( 1.f - u );
			const float radius = std::clamp( ring_radius, 18.f, 110.f ) * ( 1.f - .84f * std::pow( 1.f - u, 3.f ) );
			constexpr int steps = 64;
			static const auto unit = [] {
				std::array<math::vector3, steps> result;
				for ( int i = 0; i < steps; ++i )
				{
					const float angle = 2.f * std::numbers::pi_v<float> * i / steps;
					result[ i ] = { std::cos( angle ), std::sin( angle ), 0.f };
				}
				return result;
			}( );
			std::array<float, steps * 2> edge;
			bool complete = true;
			for ( int i = 0; i < steps; ++i )
			{
				const auto p = camera.project( channel.front( ) + unit[ i ] * radius );
				if ( !valid( p ) ) { complete = false; break; }
				edge[ i * 2 ] = p.x;
				edge[ i * 2 + 1 ] = p.y;
			}
			if ( complete && fade > 1.f )
			{
				glow.polyline( edge, tint.alpha( std::uint8_t( fade * .78f ) ), true, scale * 8.f );
				list.polyline( edge, tint.alpha( std::uint8_t( fade ) ), true, scale * 2.8f );
				list.polyline( edge, hot.alpha( std::uint8_t( fade * .85f ) ), true, scale );
			}
		}

		const auto [ x, y ] = contact.screen;
		glow.circle_filled( x, y, scale * ( 7.f + 16.f * light ), tint.alpha( std::uint8_t( alpha * .85f ) ) );
		list.circle_filled( x, y, scale * 3.f, hot.alpha( std::uint8_t( alpha ) ) );

		// Short ballistic streaks leave the point of contact and fade as they fall.
		const auto spark_alpha = tint.a * std::max( 0.f, 1.f - t / .32f );
		if ( spark_alpha < 1.f || t == 0.f ) return;
		for ( const auto& v : sparks )
		{
			auto position = [ & ]( float dt ) {
				return channel.front( ) + v * dt - math::vector3{ 0.f, 0.f, 400.f * dt * dt };
			};
			const auto head = position( t );
			if ( head.z < channel.front( ).z ) continue;
			const auto a = camera.project( position( std::max( 0.f, t - .024f ) ) );
			const auto b = camera.project( head );
			if ( !valid( a ) || !valid( b ) ) continue;
			const float points[]{ a.x, a.y, b.x, b.y };
			const xdraw::color colors[]{ tint.alpha( 0 ), hot.alpha( std::uint8_t( spark_alpha ) ) };
			glow.polyline( points, tint.alpha( std::uint8_t( spark_alpha * .7f ) ), false, 3.f * scale );
			list.polyline_gradient( points, colors, false, scale );
		}
	}
}
