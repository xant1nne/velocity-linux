#include <core/features/movement/movement_helper.hpp>
#include <core/settings.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <numbers>

namespace features::movement::helper {
	namespace {
		constexpr float k_deg_to_rad = std::numbers::pi_v<float> / 180.f;
		constexpr std::size_t k_max_segments = 64;
		constexpr int k_ray_dirs = 16;

		std::mutex g_mutex;
		std::vector<helper_segment> g_segments;
		std::atomic<bool> g_has_segments{ false };

		struct scanner_state {
			int next_dir{ 0 };
			std::chrono::steady_clock::time_point next_scan{ };
			math::vector3 last_origin{ };
		};
		scanner_state g_scan{ };

		bool valid_hit( const std::optional<velocity::game::trace_result>& tr ) noexcept
		{
			return tr && !tr->all_solid && std::isfinite( tr->fraction ) &&
				tr->fraction > 0.f && tr->fraction < 1.f &&
				std::isfinite( tr->normal.x ) && std::isfinite( tr->normal.y ) && std::isfinite( tr->normal.z );
		}

		std::optional<velocity::game::trace_result> probe(
			contact_trace query, std::uintptr_t context,
			const math::vector3& start, const math::vector3& end, int& budget )
		{
			if ( budget <= 0 ) return { };
			--budget;
			return query( start, end, { -0.25f, -0.25f, 0.f }, { 0.25f, 0.25f, 0.25f }, context );
		}

		void upsert_segment( spot_kind kind, const math::vector3& a, const math::vector3& b,
			std::chrono::steady_clock::time_point now )
		{
			const math::vector3 mid{ ( a.x + b.x ) * 0.5f, ( a.y + b.y ) * 0.5f, ( a.z + b.z ) * 0.5f };
			const float len_sq = ( b - a ).length_sqr( );
			if ( !std::isfinite( len_sq ) || len_sq < 64.f ) return; // ignore < 8u micro-noise

			std::lock_guard lock( g_mutex );
			for ( auto& seg : g_segments )
			{
				if ( seg.kind != kind ) continue;
				if ( ( seg.center - mid ).length_sqr( ) < 26.f * 26.f )
				{
					// Refresh & keep the longer segment along the same edge.
					if ( len_sq >= ( seg.b - seg.a ).length_sqr( ) * 0.85f )
					{
						seg.a = a;
						seg.b = b;
						seg.center = mid;
					}
					seg.seen_at = now;
					return;
				}
			}
			if ( g_segments.size( ) >= k_max_segments )
			{
				auto oldest = std::min_element( g_segments.begin( ), g_segments.end( ),
					[]( const helper_segment& lhs, const helper_segment& rhs ) { return lhs.seen_at < rhs.seen_at; } );
				if ( oldest != g_segments.end( ) ) *oldest = { kind, a, b, mid, now };
			}
			else
			{
				g_segments.push_back( { kind, a, b, mid, now } );
			}
			g_has_segments.store( !g_segments.empty( ), std::memory_order_release );
		}

		// Trace outward along tangent (ax, ay) on both sides to measure the physical edge length.
		void measure_horizontal_edge(
			contact_trace query, std::uintptr_t context, int& budget,
			const math::vector3& edge_pt, float nx, float ny, float standable,
			bool require_drop, math::vector3& out_a, math::vector3& out_b )
		{
			const float ax = -ny, ay = nx;
			auto walk = [ & ]( float sign ) -> float {
				float ext = 12.f;
				for ( float d = 16.f; d <= 80.f && budget > 0; d += 16.f )
				{
					const float px = edge_pt.x + ax * sign * d;
					const float py = edge_pt.y + ay * sign * d;
					// Check solid top just inside edge (-nx, -ny) and open air just outside (+nx, +ny)
					const auto top_in = probe( query, context,
						{ px - nx * 2.5f, py - ny * 2.5f, edge_pt.z + 4.f },
						{ px - nx * 2.5f, py - ny * 2.5f, edge_pt.z - 4.f }, budget );
					if ( !valid_hit( top_in ) || top_in->normal.z < standable ) break;
					const float drop_dist = require_drop ? 44.f : 12.f;
					const auto out_drop = probe( query, context,
						{ px + nx * 2.5f, py + ny * 2.5f, edge_pt.z + 2.f },
						{ px + nx * 2.5f, py + ny * 2.5f, edge_pt.z - drop_dist }, budget );
					if ( valid_hit( out_drop ) ) break;
					ext = d;
				}
				return ext;
			};
			const float pos = walk( 1.f );
			const float neg = walk( -1.f );
			out_a = { edge_pt.x - ax * neg, edge_pt.y - ay * neg, edge_pt.z + 0.35f };
			out_b = { edge_pt.x + ax * pos, edge_pt.y + ay * pos, edge_pt.z + 0.35f };
		}
	} // namespace

	void clear( )
	{
		std::lock_guard lock( g_mutex );
		g_segments.clear( );
		g_has_segments.store( false, std::memory_order_release );
	}

	void poll_scan( const math::vector3& origin, float standable_normal,
		contact_trace query, std::uintptr_t context )
	{
		const auto& cfg = settings::g_movement.m_helper;
		if ( !cfg.enabled.value || !query ||
			 !std::isfinite( origin.x ) || !std::isfinite( origin.y ) || !std::isfinite( origin.z ) )
		{
			if ( g_has_segments.load( std::memory_order_relaxed ) ) clear( );
			return;
		}

		const auto now = std::chrono::steady_clock::now( );
		if ( now < g_scan.next_scan ) return;
		g_scan.next_scan = now + std::chrono::milliseconds( 90 );

		const float range = std::clamp( cfg.range.value, 140.f, 520.f );
		const float prune_sq = ( range + 140.f ) * ( range + 140.f );
		{
			std::lock_guard lock( g_mutex );
			std::erase_if( g_segments, [ & ]( const helper_segment& s ) {
				return ( now - s.seen_at > std::chrono::seconds( 4 ) ) ||
					   ( ( s.center - origin ).length_sqr( ) > prune_sq );
			} );
			g_has_segments.store( !g_segments.empty( ), std::memory_order_release );
		}

		// Strict time & trace budget per scan so FPS is unaffected.
		const auto deadline = now + std::chrono::microseconds( 800 );
		int budget = 52;
		const float standable = std::clamp( standable_normal, 0.5f, 0.95f );

		const bool want_ps = cfg.show_pixelsurf.value;
		const bool want_eb = cfg.show_edgebug.value;
		const bool want_hs = cfg.show_headsurf.value;
		const bool want_wt = cfg.show_walltech.value;

		// Scan 2 radial directions per 90ms slice (full 360° sweep every ~0.7s).
		for ( int step = 0; step < 2 && budget > 8 && std::chrono::steady_clock::now( ) < deadline; ++step )
		{
			const int dir_idx = g_scan.next_dir;
			g_scan.next_dir = ( g_scan.next_dir + 1 ) % k_ray_dirs;
			const float ang = float( dir_idx ) * ( 360.f / float( k_ray_dirs ) ) * k_deg_to_rad;
			const float dx = std::cos( ang ), dy = std::sin( ang );

			// 1. Cast horizontal ray at waist height to find nearby wall faces (for PS, HeadSurf, WallTech).
			const math::vector3 waist{ origin.x, origin.y, origin.z + 36.f };
			const math::vector3 ray_end{ waist.x + dx * range, waist.y + dy * range, waist.z };
			const auto wall_tr = probe( query, context, waist, ray_end, budget );
			if ( valid_hit( wall_tr ) && std::fabs( wall_tr->normal.z ) < 0.2f )
			{
				const float nlen = std::hypot( wall_tr->normal.x, wall_tr->normal.y );
				if ( nlen > 0.5f )
				{
					const float nx = wall_tr->normal.x / nlen;
					const float ny = wall_tr->normal.y / nlen;
					const math::vector3 hit_pt{
						waist.x + ( ray_end.x - waist.x ) * wall_tr->fraction,
						waist.y + ( ray_end.y - waist.y ) * wall_tr->fraction,
						waist.z
					};

					// 1a. Pixel Surf: check if there's a horizontal standable ledge on/above/below this wall face.
					if ( want_ps && budget > 8 )
					{
						const math::vector3 top_s{ hit_pt.x - nx * 2.5f, hit_pt.y - ny * 2.5f, origin.z + 72.f };
						const math::vector3 top_e{ top_s.x, top_s.y, origin.z - 80.f };
						const auto ledge_tr = probe( query, context, top_s, top_e, budget );
						if ( valid_hit( ledge_tr ) && ledge_tr->normal.z >= standable )
						{
							const float lz = top_s.z + ( top_e.z - top_s.z ) * ledge_tr->fraction;
							// Confirm open air right outside the ledge (+nx, +ny).
							const auto drop_tr = probe( query, context,
								{ hit_pt.x + nx * 2.5f, hit_pt.y + ny * 2.5f, lz + 2.f },
								{ hit_pt.x + nx * 2.5f, hit_pt.y + ny * 2.5f, lz - 18.f }, budget );
							if ( !valid_hit( drop_tr ) )
							{
								math::vector3 a{ }, b{ };
								measure_horizontal_edge( query, context, budget, { hit_pt.x, hit_pt.y, lz },
									nx, ny, standable, false, a, b );
								upsert_segment( spot_kind::pixelsurf, a, b, now );
							}
						}
					}

					// 1b. Head Surf: check for overhead lip/ceiling ending cleanly at this wall (+48..+144u).
					if ( want_hs && budget > 6 )
					{
						const math::vector3 up_in_s{ hit_pt.x - nx * 2.5f, hit_pt.y - ny * 2.5f, origin.z + 24.f };
						const math::vector3 up_in_e{ up_in_s.x, up_in_s.y, origin.z + 144.f };
						const auto ceil_tr = probe( query, context, up_in_s, up_in_e, budget );
						if ( valid_hit( ceil_tr ) && ceil_tr->normal.z < -0.5f )
						{
							const float cz = up_in_s.z + ( up_in_e.z - up_in_s.z ) * ceil_tr->fraction;
							// Confirm open air just outside the overhang lip.
							const auto clear_out = probe( query, context,
								{ hit_pt.x + nx * 3.f, hit_pt.y + ny * 3.f, cz - 2.f },
								{ hit_pt.x + nx * 3.f, hit_pt.y + ny * 3.f, cz + 14.f }, budget );
							if ( !valid_hit( clear_out ) )
							{
								const float ax = -ny, ay = nx;
								const math::vector3 a{ hit_pt.x - ax * 36.f, hit_pt.y - ay * 36.f, cz - 0.35f };
								const math::vector3 b{ hit_pt.x + ax * 36.f, hit_pt.y + ay * 36.f, cz - 0.35f };
								upsert_segment( spot_kind::headsurf, a, b, now );
							}
						}
					}

					// 1c. Texturebug / Risebug: tall vertical wall with >= 80u clear drop alongside it.
					if ( want_wt && budget > 4 )
					{
						const auto tall_drop = probe( query, context,
							{ hit_pt.x + nx * 2.f, hit_pt.y + ny * 2.f, origin.z + 40.f },
							{ hit_pt.x + nx * 2.f, hit_pt.y + ny * 2.f, origin.z - 96.f }, budget );
						if ( !valid_hit( tall_drop ) )
						{
							const math::vector3 a{ hit_pt.x + nx * 0.5f, hit_pt.y + ny * 0.5f, origin.z - 64.f };
							const math::vector3 b{ hit_pt.x + nx * 0.5f, hit_pt.y + ny * 0.5f, origin.z + 56.f };
							upsert_segment( spot_kind::walltech, a, b, now );
						}
					}
				}
			}

			// 2. Edgebug drop-off rim scan: look for elevated platforms below/around the player
			//    whose edge has a >= 48u vertical drop (classic EB height).
			if ( want_eb && budget > 10 )
			{
				const float sample_dists[ 2 ]{ 64.f, std::min( 168.f, range * 0.65f ) };
				for ( float d : sample_dists )
				{
					if ( budget <= 8 ) break;
					const float sx = origin.x + dx * d;
					const float sy = origin.y + dy * d;
					const auto floor_tr = probe( query, context,
						{ sx, sy, origin.z + 24.f }, { sx, sy, origin.z - 220.f }, budget );
					if ( !valid_hit( floor_tr ) || floor_tr->normal.z < standable ) continue;
					const float fz = ( origin.z + 24.f ) + ( -244.f ) * floor_tr->fraction;

					// Step slightly further along (dx, dy) to see if the platform drops off by >= 48u.
					const float ox = sx + dx * 24.f;
					const float oy = sy + dy * 24.f;
					const auto beyond_tr = probe( query, context,
						{ ox, oy, fz + 4.f }, { ox, oy, fz - 48.f }, budget );
					if ( valid_hit( beyond_tr ) ) continue; // no drop-off

					// Bisect the exact rim between (sx, sy) and (ox, oy) and find its outward face normal.
					float lo = 0.f, hi = 24.f;
					for ( int b_it = 0; b_it < 4 && budget > 2; ++b_it )
					{
						const float mid = 0.5f * ( lo + hi );
						const auto mtr = probe( query, context,
							{ sx + dx * mid, sy + dy * mid, fz + 4.f },
							{ sx + dx * mid, sy + dy * mid, fz - 12.f }, budget );
						if ( valid_hit( mtr ) && mtr->normal.z >= standable ) lo = mid;
						else hi = mid;
					}
					const math::vector3 rim_pt{ sx + dx * lo, sy + dy * lo, fz };
					const auto face_tr = probe( query, context,
						{ rim_pt.x + dx * 8.f, rim_pt.y + dy * 8.f, fz - 2.f },
						{ rim_pt.x - dx * 8.f, rim_pt.y - dy * 8.f, fz - 2.f }, budget );
					float nx = dx, ny = dy;
					if ( valid_hit( face_tr ) && std::fabs( face_tr->normal.z ) < 0.25f )
					{
						const float nl = std::hypot( face_tr->normal.x, face_tr->normal.y );
						if ( nl > 0.5f ) { nx = face_tr->normal.x / nl; ny = face_tr->normal.y / nl; }
					}
					math::vector3 a{ }, b{ };
					measure_horizontal_edge( query, context, budget, rim_pt, nx, ny, standable, true, a, b );
					upsert_segment( spot_kind::edgebug, a, b, now );
					break;
				}
			}
		}
	}

	bool has_active_segments( ) noexcept
	{
		return settings::g_movement.m_helper.enabled.value && g_has_segments.load( std::memory_order_acquire );
	}

	std::vector<helper_segment> snapshot_segments( )
	{
		std::lock_guard lock( g_mutex );
		return g_segments;
	}
} // namespace features::movement::helper
