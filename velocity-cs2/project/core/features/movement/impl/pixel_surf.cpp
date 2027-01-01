#include <core/features/movement/air_model.hpp>
#include <core/features/movement/movement_feedback.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <vector>

namespace features::movement {
	namespace {
		constexpr float k_skin = 0.03125f;
		constexpr float k_entry_gap = 0.015f;
		constexpr float k_on_edge_speed = -12.f;
		constexpr float k_tick_f = 1.f / 64.f;
		constexpr int k_own_traces = 240;
		constexpr int k_far_traces = 128;
		constexpr int k_trial_ticks = 32;
		constexpr int k_max_sim_ticks = 280;
		constexpr double k_budget_ms = 2.5;

		enum class trial_kind : std::uint8_t {
			nothing = 0,
			holds = 1,
			falls = 2,
			lands = 3
		};

		struct trial_result {
			float s{ 0.f };
			trial_kind what{ trial_kind::nothing };
			int slips{ 0 };
			int first_slip{ 0 };
			int first_touch{ 0 };
			int last_tick{ 0 };
		};

		struct persistent_state {
			std::uintptr_t pawn{ 0 };
			int last_cmd{ -1 };
			bool locked{ false };
			bool hold{ false };
			bool bracket{ false };
			int slips{ 0 };
			float last_vz{ 0.f };
			float s{ 0.f };
			float low{ 0.f };
			float high{ 0.f };
			float normal_x{ 0.f };
			float normal_y{ 0.f };
			math::vector3 point{ };
			float ledge_z{ 0.f };
			air_move_plan plan{ };
			float plan_cut{ 0.f };
		};

		struct ledge_info {
			bool found{ false };
			float score{ 10000.f };
			float normal_x{ 0.f };
			float normal_y{ 0.f };
			math::vector3 point{ };
			float ledge_z{ 0.f };
			float gap{ 0.f };
		};

		struct rim_state {
			air_rules air{ };
			air_player start{ };
			float face{ 0.f };
			float top{ 0.f };
			float along_x{ 0.f };
			float along_y{ 0.f };
			float accel{ 0.f };
			float least{ 0.003f };
		};

		struct ahead_plan {
			int held{ 0 };
			bool lands{ false };
			float gap{ 0.f };
			air_move_plan first{ };
			float cut{ 0.f };
			air_player after{ };
		};

		struct search_ctx {
			contact_trace query{ nullptr };
			std::uintptr_t context{ 0 };
			contact_path path{ };
			air_rules air{ };
			air_player start{ };
			float view_yaw{ 0.f };
			float wall_yaw{ 0.f };
			float side{ 1.f };
			float wish_speed{ 30.f };
			float along{ 0.f };
			float max_angle{ 90.f };
			float min_angle{ 0.f };
			bool slipping{ false };
			int needed{ 4 };
			int used_traces{ 0 };
			int trace_limit{ k_own_traces };
			int traces_ok{ 0 };
			int traces_null{ 0 };
			int traces_solid{ 0 };
			int sim_ticks{ 0 };
			bool out_of_budget{ false };
			std::chrono::steady_clock::time_point deadline{ };
			ledge_info ledge{ };
			std::vector<trial_result> trials{ };
			trial_result best{ };
			bool have_best{ false };
		};

		bool in_budget( search_ctx& s ) noexcept
		{
			if ( s.sim_ticks < k_max_sim_ticks && std::chrono::steady_clock::now( ) < s.deadline )
				return true;
			s.out_of_budget = true;
			return false;
		}

		float gap_of( const math::vector3& origin, const math::vector3& mins, const math::vector3& maxs,
			float nx, float ny, const math::vector3& point ) noexcept
		{
			const float half_x = std::max( std::fabs( mins.x ), std::fabs( maxs.x ) );
			const float half_y = std::max( std::fabs( mins.y ), std::fabs( maxs.y ) );
			return ( ( origin.x - point.x ) * nx + ( origin.y - point.y ) * ny ) -
				( std::fabs( nx ) * half_x + std::fabs( ny ) * half_y );
		}

		float gap_to_face( const math::vector3& origin, const math::vector3& mins, const math::vector3& maxs,
			float nx, float ny, float face ) noexcept
		{
			const float half_x = std::max( std::fabs( mins.x ), std::fabs( maxs.x ) );
			const float half_y = std::max( std::fabs( mins.y ), std::fabs( maxs.y ) );
			return ( origin.x * nx + origin.y * ny ) - face - ( std::fabs( nx ) * half_x + std::fabs( ny ) * half_y );
		}

		bool valid_hit( const std::optional<velocity::game::trace_result>& tr ) noexcept
		{
			return tr && !tr->all_solid && std::isfinite( tr->fraction ) && tr->fraction >= 0.f && tr->fraction < 1.f &&
				air_finite( tr->normal );
		}

		std::optional<velocity::game::trace_result> small_box( search_ctx& s,
			const math::vector3& start, const math::vector3& end )
		{
			if ( s.used_traces >= s.trace_limit ) return { };
			++s.used_traces;
			const auto tr = s.query( start, end, { -0.125f, -0.125f, 0.f }, { 0.125f, 0.125f, 0.125f }, s.context );
			if ( !tr ) ++s.traces_null;
			else if ( tr->all_solid ) ++s.traces_solid;
			else ++s.traces_ok;
			return tr;
		}

		struct floor_sample {
			bool ok{ false };
			float z{ 0.f };
		};

		floor_sample floor_at( search_ctx& s, float x, float y )
		{
			floor_sample out{ };
			const math::vector3 start{ x, y, s.path.origin.z + 12.f };
			const math::vector3 end{ x, y, s.path.origin.z - 128.f };
			const auto tr = small_box( s, start, end );
			if ( !valid_hit( tr ) ) return out;
			out.ok = tr->normal.z >= s.path.standable_normal;
			out.z = start.z + ( end.z - start.z ) * tr->fraction;
			return out;
		}

		bool ledge_begins( const floor_sample& far_f, const floor_sample& near_f ) noexcept
		{
			return far_f.ok && ( !near_f.ok || near_f.z + 3.f < far_f.z );
		}

		bool look_at_side( search_ctx& s, float dir_x, float dir_y, float ledge_z, float dz,
			float near_by, float far_off, const float* heights, int count )
		{
			for ( int i = 0; i < 7 && s.used_traces < s.trace_limit; ++i )
			{
				const float mid = 0.5f * ( near_by + far_off );
				const auto f = floor_at( s, s.path.origin.x + dir_x * mid, s.path.origin.y + dir_y * mid );
				if ( f.ok && std::fabs( f.z - ledge_z ) <= 2.f ) far_off = mid;
				else near_by = mid;
			}
			for ( int i = 0; i < count; ++i )
			{
				const math::vector3 start{ s.path.origin.x, s.path.origin.y, ledge_z - heights[ i ] };
				const math::vector3 end{ s.path.origin.x + dir_x * ( far_off + 2.f ), s.path.origin.y + dir_y * ( far_off + 2.f ), start.z };
				const auto tr = small_box( s, start, end );
				if ( s.used_traces >= s.trace_limit ) return false;
				if ( !valid_hit( tr ) || std::fabs( tr->normal.z ) >= 0.2f ) continue;

				float nx = tr->normal.x, ny = tr->normal.y;
				const float sq = nx * nx + ny * ny;
				if ( !( sq > 0.25f ) ) continue;
				const float inv = 1.f / std::sqrt( sq );
				nx *= inv;
				ny *= inv;
				air_snap_axis( nx, ny );
				if ( -( dir_x * nx + dir_y * ny ) < 0.75f ) continue;

				const float support = ( std::fabs( nx ) + std::fabs( ny ) ) * 0.125f;
				const math::vector3 pt{
					start.x + ( end.x - start.x ) * tr->fraction - support * nx,
					start.y + ( end.y - start.y ) * tr->fraction - support * ny,
					ledge_z
				};
				const float gap = gap_of( s.path.origin, s.path.mins, s.path.maxs, nx, ny, pt );
				if ( std::fabs( gap ) <= 8.f )
				{
					const float score = std::max( dz, 0.f ) * 0.005f + std::fabs( gap - k_skin );
					if ( score < s.ledge.score )
					{
						s.ledge.found = true;
						s.ledge.score = score;
						s.ledge.normal_x = nx;
						s.ledge.normal_y = ny;
						s.ledge.point = pt;
						s.ledge.ledge_z = ledge_z;
						s.ledge.gap = gap;
					}
				}
			}
			return true;
		}

		// Exact 1-to-1 port of Solace's FindLedge: locked ledge reuse -> 16 dirs (12u/20u) -> 16 dirs narrow hull ring.
		void find_ledge( search_ctx& s, const persistent_state& st )
		{
			static constexpr float k_heights[ 2 ]{ 1.f, 0.25f };
			if ( st.locked )
			{
				const float gap = gap_of( s.path.origin, s.path.mins, s.path.maxs, st.normal_x, st.normal_y, st.point );
				const float dz = s.path.origin.z - st.ledge_z;
				if ( std::fabs( gap ) <= 8.f && dz <= 128.f && dz >= -8.f )
				{
					s.ledge.found = true;
					s.ledge.normal_x = st.normal_x;
					s.ledge.normal_y = st.normal_y;
					s.ledge.point = st.point;
					s.ledge.ledge_z = st.ledge_z;
					s.ledge.gap = gap;
					return;
				}
			}

			// Pass 1: 16 directions at 12u and 20u out.
			for ( int i = 0; i < 16 && s.used_traces + 2 <= s.trace_limit; ++i )
			{
				const float ang = static_cast<float>( i ) * ( 2.f * std::numbers::pi_v<float> / 16.f );
				const float c = std::cos( ang ), sn = std::sin( ang );
				const auto near_f = floor_at( s, s.path.origin.x + c * 12.f, s.path.origin.y + sn * 12.f );
				const auto far_f = floor_at( s, s.path.origin.x + c * 20.f, s.path.origin.y + sn * 20.f );
				if ( !ledge_begins( far_f, near_f ) ) continue;
				const float dz = s.path.origin.z - far_f.z;
				if ( dz < -8.f || dz > 128.f ) continue;
				if ( !look_at_side( s, c, sn, far_f.z, dz, 12.f, 20.f, k_heights, 1 ) ) break;
			}
			if ( s.ledge.found || s.used_traces >= s.trace_limit ) return;

			// Pass 2: narrow ledges right at the hull boundary (support - 4 .. support + 8).
			s.trace_limit += k_far_traces;
			const float half_x = std::max( std::fabs( s.path.mins.x ), std::fabs( s.path.maxs.x ) );
			const float half_y = std::max( std::fabs( s.path.mins.y ), std::fabs( s.path.maxs.y ) );
			for ( int i = 0; i < 16 && s.used_traces + 2 <= s.trace_limit; ++i )
			{
				const float ang = static_cast<float>( i ) * ( 2.f * std::numbers::pi_v<float> / 16.f );
				const float c = std::cos( ang ), sn = std::sin( ang );
				const float support = std::fabs( c ) * half_x + std::fabs( sn ) * half_y;
				const auto base_f = floor_at( s, s.path.origin.x + ( support - 4.f ) * c, s.path.origin.y + ( support - 4.f ) * sn );
				float before = support - 4.f;
				for ( float step : { -2.f, 0.f, 2.f, 4.f, 6.f, 8.f } )
				{
					const float at = support + step;
					const auto f = floor_at( s, s.path.origin.x + at * c, s.path.origin.y + at * sn );
					if ( !ledge_begins( f, base_f ) )
					{
						before = at;
						continue;
					}
					const float dz = s.path.origin.z - f.z;
					if ( dz >= -8.f && dz <= 128.f && !look_at_side( s, c, sn, f.z, dz, before, at, k_heights, 2 ) )
						return;
					break;
				}
			}
			if ( s.ledge.found ) return;

			// Pass 3: flush wall & wall-seam detector (Mirage mid / window / connector walls
			// where an upper wall extends above origin.z + 12 so floor_at starts all_solid).
			float best_wall_gap = 8.5f;
			float best_nx = 0.f, best_ny = 0.f;
			math::vector3 best_wall_pt{ };
			bool found_wall = false;
			const math::vector3 hull_maxs = air_hull_top( s.air, s.start.ducked );
			for ( int i = 0; i < 16; ++i )
			{
				const float ang = static_cast<float>( i ) * ( 2.f * std::numbers::pi_v<float> / 16.f );
				const float c = std::cos( ang ), sn = std::sin( ang );
				const math::vector3 end{ s.path.origin.x + c * 8.5f, s.path.origin.y + sn * 8.5f, s.path.origin.z };
				const auto tr = s.query( s.path.origin, end, s.path.mins, hull_maxs, s.context );
				if ( !tr ) { ++s.traces_null; continue; }
				if ( tr->all_solid ) { ++s.traces_solid; continue; }
				++s.traces_ok;
				if ( tr->fraction >= 1.f || !air_finite( tr->normal ) || std::fabs( tr->normal.z ) >= 0.25f ) continue;

				float nx = tr->normal.x, ny = tr->normal.y;
				const float sq = nx * nx + ny * ny;
				if ( !( sq > 0.25f ) ) continue;
				const float inv = 1.f / std::sqrt( sq );
				nx *= inv;
				ny *= inv;
				air_snap_axis( nx, ny );
				const float hit_x = s.path.origin.x + c * 8.5f * tr->fraction;
				const float hit_y = s.path.origin.y + sn * 8.5f * tr->fraction;
				const float support = std::fabs( nx ) * half_x + std::fabs( ny ) * half_y;
				const math::vector3 wall_pt{ hit_x - nx * support, hit_y - ny * support, s.path.origin.z };
				const float gap = gap_of( s.path.origin, s.path.mins, s.path.maxs, nx, ny, wall_pt );
				if ( gap >= -0.5f && gap < best_wall_gap )
				{
					best_wall_gap = gap;
					best_nx = nx;
					best_ny = ny;
					best_wall_pt = wall_pt;
					found_wall = true;
				}
			}
			if ( found_wall )
			{
				// Probe straight down along the wall face (0.03125u off the face) with the player
				// hull to locate any horizontal trim, window sill, or brush seam below us.
				const float shift = std::max( best_wall_gap - k_skin, 0.f );
				const math::vector3 start_down{
					s.path.origin.x - best_nx * shift,
					s.path.origin.y - best_ny * shift,
					s.path.origin.z
				};
				const math::vector3 end_down{ start_down.x, start_down.y, start_down.z - 128.f };
				float seam_z = s.path.origin.z;
				if ( const auto dtr = s.query( start_down, end_down, s.path.mins, hull_maxs, s.context );
					 dtr && !dtr->all_solid && dtr->fraction < 1.f && air_finite( dtr->normal ) && dtr->normal.z >= 0.05f )
				{
					seam_z = start_down.z + ( end_down.z - start_down.z ) * dtr->fraction;
				}
				s.ledge.found = true;
				s.ledge.normal_x = best_nx;
				s.ledge.normal_y = best_ny;
				s.ledge.point = { best_wall_pt.x, best_wall_pt.y, seam_z };
				s.ledge.ledge_z = seam_z;
				s.ledge.gap = best_wall_gap;
			}
		}

		float yaw_along( float nx, float ny, float ref_yaw ) noexcept
		{
			float yaw = std::atan2( ny, nx ) * ( 180.f / std::numbers::pi_v<float> ) + 90.f;
			if ( std::fabs( air_wrap_yaw( ( yaw + 180.f ) - ref_yaw ) ) < std::fabs( air_wrap_yaw( yaw - ref_yaw ) ) )
				yaw += 180.f;
			return air_wrap_yaw( yaw );
		}

		float asin_degrees( float part ) noexcept
		{
			return std::asin( std::clamp( part, -1.f, 1.f ) ) * ( 180.f / std::numbers::pi_v<float> ) + 0.25f;
		}

		// Convert Solace's parametric `s` (-1..+1) to a whole-key (A/D = +-1) air_move_plan.
		air_move_plan plan_for_s( const search_ctx& sc, float s ) noexcept
		{
			const float angle = sc.max_angle - ( sc.max_angle - sc.min_angle ) * std::fabs( s );
			const float sign = s >= 0.f ? -sc.side : sc.side;
			air_move_plan out{ };
			if ( sc.along <= sc.wish_speed )
			{
				const float rad = ( 90.f - angle ) * sign * ( std::numbers::pi_v<float> / 180.f );
				const float fwd = std::fabs( std::cos( rad ) ) < 1e-5f ? 0.f : std::cos( rad );
				const float lft = std::fabs( std::sin( rad ) ) < 1e-5f ? 0.f : std::sin( rad );
				const float dir_deg = sc.wall_yaw + std::atan2( lft, fwd ) * ( 180.f / std::numbers::pi_v<float> );
				out.left = lft >= 0.f ? 1.f : -1.f;
				out.yaw = air_wrap_yaw( dir_deg - out.left * 90.f );
			}
			else
			{
				out.yaw = air_wrap_yaw( ( s >= 0.f ? sc.side : -sc.side ) * angle + sc.wall_yaw );
				out.left = sign;
			}
			return out;
		}

		void wish_from_plan( const air_move_plan& plan, float& wx, float& wy ) noexcept
		{
			if ( plan.left == 0.f ) { wx = 0.f; wy = 0.f; return; }
			const float rad = plan.yaw * ( std::numbers::pi_v<float> / 180.f );
			wx = -std::sin( rad ) * plan.left;
			wy = std::cos( rad ) * plan.left;
			const float len = std::hypot( wx, wy );
			if ( len > 0.f ) { wx /= len; wy /= len; }
		}

		trial_result run_air_trial( search_ctx& sc, const air_move_plan& plan, int ticks )
		{
			trial_result out{ };
			if ( !in_budget( sc ) ) return out;
			float wx = 0.f, wy = 0.f;
			wish_from_plan( plan, wx, wy );
			const float strength = plan.left != 0.f ? 1.f : 0.f;

			air_player p = sc.start;
			air_rules rules = sc.air;
			float before_vz = p.velocity.z;
			float before_z = p.origin.z;
			bool slipping = sc.slipping;

			for ( int tick = 1; tick <= ticks; ++tick )
			{
				if ( !in_budget( sc ) ) break;
				++sc.sim_ticks;
				air_tick( rules, p, wx, wy, strength, sc.query, sc.context );
				out.last_tick = tick;
				const float dz = p.origin.z - sc.ledge.ledge_z;
				if ( p.on_ground )
				{
					out.what = dz >= -2.f ? trial_kind::lands : trial_kind::falls;
					return out;
				}
				if ( dz < -8.f )
				{
					out.what = trial_kind::falls;
					return out;
				}
				const float vz = p.velocity.z;
				bool slip = false;
				if ( dz <= 2.f && std::fabs( gap_of( p.origin, sc.path.mins, sc.path.maxs, sc.ledge.normal_x, sc.ledge.normal_y, sc.ledge.point ) ) <= 2.f )
				{
					if ( out.first_touch == 0 ) out.first_touch = tick;
					slip = vz <= 0.5f && vz >= -8.f && ( before_vz <= -15.f || ( slipping && std::fabs( p.origin.z - before_z ) <= 1.f ) );
				}
				if ( slip )
				{
					slipping = true;
					++out.slips;
					if ( out.first_slip == 0 ) out.first_slip = tick;
					if ( out.slips >= sc.needed )
					{
						out.what = trial_kind::holds;
						return out;
					}
				}
				else if ( out.slips > 0 )
				{
					out.what = ( vz > 0.5f || dz > 2.f ) ? trial_kind::lands : trial_kind::falls;
					return out;
				}
				else
				{
					slipping = false;
				}
				before_vz = vz;
				before_z = p.origin.z;
			}
			if ( !sc.slipping && out.what == trial_kind::nothing && out.slips > 1 && out.last_tick >= ticks )
				out.what = trial_kind::holds;
			return out;
		}

		trial_result try_s( search_ctx& sc, float s, int ticks )
		{
			trial_result out = run_air_trial( sc, plan_for_s( sc, s ), ticks );
			out.s = s;
			sc.trials.push_back( out );
			bool better = !sc.have_best;
			if ( !better )
			{
				const bool holds = out.what == trial_kind::holds;
				const bool best_holds = sc.best.what == trial_kind::holds;
				if ( holds != best_holds ) better = holds;
				else if ( out.slips != sc.best.slips ) better = out.slips > sc.best.slips;
				else better = out.slips >= 1 && out.first_slip < sc.best.first_slip;
			}
			if ( better )
			{
				sc.best = out;
				sc.have_best = true;
			}
			return out;
		}

		bool find_between( const std::vector<trial_result>& sorted, float& a, float& b, trial_kind& what ) noexcept
		{
			for ( std::size_t i = 1; i < sorted.size( ); ++i )
			{
				const auto one = sorted[ i - 1 ].what, two = sorted[ i ].what;
				if ( ( one == trial_kind::falls && two == trial_kind::lands ) ||
					 ( one == trial_kind::lands && two == trial_kind::falls ) )
				{
					a = sorted[ i - 1 ].s;
					b = sorted[ i ].s;
					what = one;
					return true;
				}
			}
			return false;
		}

		float refine_edge( search_ctx& sc, float good, float bad, int ticks )
		{
			for ( int i = 0; i < 6 && in_budget( sc ); ++i )
			{
				const float mid = 0.5f * ( good + bad );
				const auto t = try_s( sc, mid, ticks );
				if ( t.what == trial_kind::nothing ) break;
				if ( t.what == trial_kind::holds ) good = mid;
				else bad = mid;
			}
			return good;
		}

		float away_after_one( search_ctx& sc, float s )
		{
			float wx = 0.f, wy = 0.f;
			const auto plan = plan_for_s( sc, s );
			wish_from_plan( plan, wx, wy );
			air_player p = sc.start;
			air_rules rules = sc.air;
			++sc.sim_ticks;
			air_tick( rules, p, wx, wy, plan.left != 0.f ? 1.f : 0.f, sc.query, sc.context );
			return p.velocity.x * sc.ledge.normal_x + p.velocity.y * sc.ledge.normal_y;
		}

		// Solace's Approach: steer toward 1/32 off the wall when no multi-tick hold is found yet.
		float approach_s( search_ctx& sc, float fallback )
		{
			if ( !in_budget( sc ) ) return fallback;
			const float off = sc.ledge.gap - k_skin;
			const float ticks = std::fabs( off ) * 64.f;
			const float speed = ticks <= 11.f ? ticks : std::min( 11.f + ( ticks - 11.f ) * 0.5f, 27.f );
			const float target = off > 0.f ? -speed : speed;

			const float low_v = away_after_one( sc, -1.f );
			const float high_v = away_after_one( sc, 1.f );
			if ( !std::isfinite( low_v ) || !std::isfinite( high_v ) ) return fallback;
			const float min_v = std::min( low_v, high_v );
			const float max_v = std::max( low_v, high_v );
			if ( target <= min_v ) return low_v <= high_v ? -1.f : 1.f;
			if ( target >= max_v ) return low_v >= high_v ? -1.f : 1.f;

			float lo = -1.f, hi = 1.f;
			const bool inc = high_v > low_v;
			for ( int i = 0; i < 8 && in_budget( sc ); ++i )
			{
				const float mid = 0.5f * ( lo + hi );
				const float v = away_after_one( sc, mid );
				if ( !std::isfinite( v ) ) break;
				if ( ( v < target ) == inc ) lo = mid;
				else hi = mid;
			}
			return 0.5f * ( lo + hi );
		}

		// Full Solace FindWay fallback running on AirModel.
		air_move_plan find_way_fallback( search_ctx& sc, persistent_state& st, bool same )
		{
			const float before = same ? st.s : 0.f;
			const auto choose = [ & ]( float s, bool hold ) -> air_move_plan {
				st.hold = hold;
				st.s = s;
				return plan_for_s( sc, s );
			};
			const auto approach = [ & ]( ) -> air_move_plan {
				const float s = approach_s( sc, before );
				if ( !sc.out_of_budget ) st.bracket = false;
				return choose( s, false );
			};

			if ( same && st.hold )
			{
				const auto t = run_air_trial( sc, st.plan, k_trial_ticks );
				if ( t.what == trial_kind::holds || ( t.what == trial_kind::nothing && sc.out_of_budget ) )
				{
					st.hold = true;
					return st.plan;
				}
			}
			if ( !in_budget( sc ) ) return choose( before, false );

			const float fall = sc.air.gravity * 0.5f * 0.5f * -0.5f;
			if ( std::min( sc.start.velocity.z * 0.5f + fall, 0.f ) + sc.start.origin.z - sc.ledge.ledge_z > 26.f )
				return approach( );

			const auto first = try_s( sc, 0.f, k_trial_ticks );
			if ( first.what == trial_kind::holds )
			{
				st.bracket = true;
				st.low = 0.f;
				st.high = 0.f;
				return choose( 0.f, true );
			}
			if ( first.what == trial_kind::nothing && first.first_touch < 1 && first.slips < 1 )
				return approach( );

			const int reach = first.last_tick + sc.needed;
			const int ticks = reach < 27 ? std::max( reach, 6 ) + 6 : k_trial_ticks;

			auto sorted_trials = [ & ]( ) {
				auto v = sc.trials;
				std::stable_sort( v.begin( ), v.end( ), []( const trial_result& a, const trial_result& b ) { return a.s < b.s; } );
				return v;
			};

			float a = 0.f, b = 0.f;
			trial_kind what = trial_kind::nothing;
			bool scan = true;
			if ( same && st.bracket )
			{
				const float lo = st.low, hi = st.high;
				if ( in_budget( sc ) ) try_s( sc, std::clamp( 0.5f * ( lo + hi ), -1.f, 1.f ), ticks );
				const float width = std::max( hi - lo, 0.03f );
				if ( in_budget( sc ) ) try_s( sc, std::clamp( lo - width, -1.f, 1.f ), ticks );
				if ( in_budget( sc ) ) try_s( sc, std::clamp( hi + width, -1.f, 1.f ), ticks );
				scan = sc.best.what != trial_kind::holds && !find_between( sorted_trials( ), a, b, what );
			}
			if ( scan )
			{
				for ( float s : { -0.875f, -0.625f, -0.375f, -0.125f, 0.125f, 0.375f, 0.625f, 0.875f } )
				{
					if ( !in_budget( sc ) ) break;
					try_s( sc, s, ticks );
				}
			}

			const auto sorted = sorted_trials( );
			if ( sc.best.what == trial_kind::holds )
			{
				float best_s = sc.best.s, lo = best_s, hi = best_s;
				int at = -1;
				for ( int i = 0; i < int( sorted.size( ) ); ++i )
					if ( sorted[ i ].s == best_s ) { at = i; break; }
				if ( at >= 0 )
				{
					int from = at, to = at;
					while ( from > 0 && sorted[ from - 1 ].what == trial_kind::holds ) --from;
					while ( to + 1 < int( sorted.size( ) ) && sorted[ to + 1 ].what == trial_kind::holds ) ++to;
					const float below = from > 0 ? sorted[ from - 1 ].s : sorted[ from ].s;
					const float above = to + 1 < int( sorted.size( ) ) ? sorted[ to + 1 ].s : sorted[ to ].s;
					lo = below < sorted[ from ].s ? refine_edge( sc, sorted[ from ].s, below, ticks ) : sorted[ from ].s;
					hi = sorted[ to ].s < above ? refine_edge( sc, sorted[ to ].s, above, ticks ) : sorted[ to ].s;
					const float mid = 0.5f * ( lo + hi );
					if ( in_budget( sc ) && try_s( sc, mid, ticks ).what == trial_kind::holds ) best_s = mid;
				}
				st.bracket = true;
				st.low = std::min( lo, hi );
				st.high = std::max( lo, hi );
				return choose( best_s, true );
			}

			if ( find_between( sorted, a, b, what ) )
			{
				for ( int i = 0; i < 8 && in_budget( sc ); ++i )
				{
					const float mid = 0.5f * ( a + b );
					const auto t = try_s( sc, mid, ticks );
					if ( t.what == trial_kind::holds )
					{
						st.bracket = true;
						st.low = std::min( a, b );
						st.high = std::max( a, b );
						return choose( mid, true );
					}
					if ( t.what == what ) a = mid;
					else if ( t.what != trial_kind::nothing ) b = mid;
					else break;
				}
			}
			return approach( );
		}

		// ---- Fast Steer + Back path (flat horizontal ledges) ----
		bool measure_rim( search_ctx& s, rim_state& edge )
		{
			// Ensure rim measurement always has enough trace headroom even if find_ledge was busy.
			if ( s.trace_limit - s.used_traces < 16 ) s.trace_limit = s.used_traces + 16;
			const float nx = s.ledge.normal_x, ny = s.ledge.normal_y;
			const float half_x = std::max( std::fabs( s.path.mins.x ), std::fabs( s.path.maxs.x ) );
			const float half_y = std::max( std::fabs( s.path.mins.y ), std::fabs( s.path.maxs.y ) );
			const float box = ( std::fabs( nx ) + std::fabs( ny ) ) * 0.125f;
			const float cx = -nx * half_x, cy = -ny * half_y;
			const bool flat = ( cx == 0.f || cy == 0.f );
			const int places = flat ? 3 : 1;
			const float out = std::max( s.ledge.gap + 2.f, 4.f );
			const float in = std::max( 4.f - s.ledge.gap, 4.f );
			float sx = cx, sy = cy;
			bool found = false;
			for ( int i = 0; i < places * 2 && !found; ++i )
			{
				const float down = i < places ? 0.75f : 0.3f;
				const float shift = ( i % places == 0 ) ? 0.f : ( i % places == 1 ? 14.f : -14.f );
				sx = cx + ( cx == 0.f ? shift : 0.f );
				sy = cy + ( cy == 0.f ? shift : 0.f );
				const math::vector3 start{ s.path.origin.x + sx + nx * out, s.path.origin.y + sy + ny * out, s.ledge.ledge_z - down };
				const math::vector3 end{ s.path.origin.x + sx - nx * in, s.path.origin.y + sy - ny * in, start.z };
				const auto tr = small_box( s, start, end );
				if ( !valid_hit( tr ) || ( tr->normal.x * nx + tr->normal.y * ny ) < 0.99f ) continue;
				const float x = start.x + ( end.x - start.x ) * tr->fraction;
				const float y = start.y + ( end.y - start.y ) * tr->fraction;
				edge.face = x * nx + y * ny - box - k_skin;
				found = true;
			}
			if ( !found ) return false;

			const math::vector3 corner{ s.path.origin.x + sx, s.path.origin.y + sy, 0.f };
			const float inside = corner.x * nx + corner.y * ny - edge.face + 1.f;
			const math::vector3 over{ corner.x - nx * inside, corner.y - ny * inside, s.ledge.ledge_z + 4.f };
			const math::vector3 under{ over.x, over.y, s.ledge.ledge_z - 4.f };
			const auto tr = small_box( s, over, under );
			if ( !valid_hit( tr ) || tr->normal.z < s.path.standable_normal ) return false;
			edge.top = over.z + ( under.z - over.z ) * tr->fraction - k_skin;
			return true;
		}

		bool on_edge( const rim_state& edge, const air_player& p ) noexcept
		{
			const float h = p.origin.z - edge.top;
			return p.velocity.z > k_on_edge_speed && p.velocity.z <= 2.f && h > -0.2f && h < 0.2f;
		}

		float speed_to_gap( float off ) noexcept
		{
			const float ticks = std::fabs( off ) * 64.f;
			const float speed = ticks <= 11.f ? ticks : std::min( 11.f + ( ticks - 11.f ) * 0.5f, 27.f );
			return off > 0.f ? -speed : speed;
		}

		air_move_plan key_for( const ledge_info& ledge, const rim_state& edge, const air_player& p,
			float view_yaw, float target, float& wx, float& wy, float part = 1.f ) noexcept
		{
			air_move_plan plan{ };
			wx = wy = 0.f;
			plan.yaw = air_wrap_yaw( view_yaw );
			if ( std::fabs( target ) < 0.0002f ) return plan;

			air_planner planner{ };
			planner.normal_x = ledge.normal_x;
			planner.normal_y = ledge.normal_y;
			planner.along_x = edge.along_x;
			planner.along_y = edge.along_y;
			planner.velocity = p.velocity;
			planner.wish_speed = edge.air.air_wishspeed;
			planner.accel = static_cast<double>( edge.accel * p.friction * part );
			planner.ref_yaw = view_yaw;
			planner.nothing_for_zero = true;
			if ( !planner.solve( target, plan ) )
			{
				plan = air_make_plan( target > 0.f ? -ledge.normal_x : ledge.normal_x,
					target > 0.f ? -ledge.normal_y : ledge.normal_y, view_yaw, 1.f );
			}
			wish_from_plan( plan, wx, wy );
			return plan;
		}

		ahead_plan look_ahead( search_ctx& sc, rim_state& edge, const air_player& start,
			float into, float then, int ticks )
		{
			ahead_plan out{ };
			air_player p = start;
			for ( int i = 0; i < ticks; ++i )
			{
				const float away = p.velocity.x * sc.ledge.normal_x + p.velocity.y * sc.ledge.normal_y;
				float wx = 0.f, wy = 0.f;
				const air_move_plan plan = key_for( sc.ledge, edge, p, sc.view_yaw, away + ( i == 0 ? into : then ), wx, wy );
				air_tick( edge.air, p, wx, wy, plan.left != 0.f ? 1.f : 0.f, sc.query, sc.context );
				if ( i == 0 ) { out.first = plan; out.after = p; }
				if ( p.on_ground ) { out.lands = true; break; }
				if ( !on_edge( edge, p ) ) break;
				++out.held;
				out.gap = gap_to_face( p.origin, edge.air.mins, edge.air.maxs, sc.ledge.normal_x, sc.ledge.normal_y, edge.face );
			}
			return out;
		}

		bool recover_gap_back( search_ctx& sc, rim_state& edge, const air_player& start, ahead_plan& out )
		{
			const float now = gap_to_face( start.origin, edge.air.mins, edge.air.maxs, sc.ledge.normal_x, sc.ledge.normal_y, edge.face );
			bool found = false;
			for ( int k = 0; k < 180; ++k )
			{
				if ( ( k & 15 ) == 0 && std::chrono::steady_clock::now( ) >= sc.deadline ) break;
				const float a = std::fmod( 0.5f + float( k ) * 0.6180340f, 1.f );
				const float b = std::fmod( 0.25f + float( k ) * 0.7548777f, 1.f );
				const float c = std::fmod( 0.75f + float( k ) * 0.5698403f, 1.f );
				const float part = static_cast<float>( 10 + static_cast<int>( a * 22.f ) ) / 64.f;
				const float wide = 0.006f + 0.02f * b;
				if ( now + wide > 0.0268f ) continue;

				air_player p = start;
				float away = p.velocity.x * sc.ledge.normal_x + p.velocity.y * sc.ledge.normal_y;
				float wx = 0.f, wy = 0.f;
				const air_move_plan first = key_for( sc.ledge, edge, p, sc.view_yaw, away - wide / ( part * k_tick_f ), wx, wy, part );
				if ( first.left == 0.f ) continue;
				air_tick( edge.air, p, wx, wy, 1.f, sc.query, sc.context, part * k_tick_f );
				if ( p.on_ground || p.touched || p.origin.z - edge.top < -0.16f ) continue;

				away = p.velocity.x * sc.ledge.normal_x + p.velocity.y * sc.ledge.normal_y;
				const air_move_plan second = key_for( sc.ledge, edge, p, sc.view_yaw, away + edge.least * ( 1.f + 14.f * c * c ), wx, wy, 1.f - part );
				if ( second.left == 0.f ) continue;

				const float yaw = ( second.left * first.left > 0.f ) ? second.yaw : air_wrap_yaw( second.yaw + 180.f );
				const float turn = air_wrap_yaw( yaw - first.yaw );
				const float rad = ( first.yaw + turn ) * ( std::numbers::pi_v<float> / 180.f );
				wx = -std::sin( rad ) * first.left;
				wy = std::cos( rad ) * first.left;
				const float len = std::hypot( wx, wy );
				if ( len <= 0.f ) continue;
				air_tick( edge.air, p, wx / len, wy / len, 1.f, sc.query, sc.context, ( 1.f - part ) * k_tick_f );
				if ( p.on_ground || !on_edge( edge, p ) ) continue;

				const float gap = gap_to_face( p.origin, edge.air.mins, edge.air.maxs, sc.ledge.normal_x, sc.ledge.normal_y, edge.face );
				if ( gap < now + 0.004f ) continue;

				const ahead_plan then = look_ahead( sc, edge, p, edge.least, edge.least, 4 );
				if ( then.held < 2 ) continue;

				const float worth = gap + ( p.origin.z - edge.top ) * 0.25f;
				if ( !found || then.held > out.held || ( then.held == out.held && worth > out.gap ) )
				{
					found = true;
					out.held = then.held;
					out.gap = worth;
					out.first = first;
					out.first.cut_turn = turn;
					out.cut = part;
					out.after = p;
				}
				if ( out.held >= 4 && k > 48 ) break;
			}
			return found;
		}

		bool steer_flat_ledge( search_ctx& sc, air_move_plan& out_plan, float& out_cut, const char*& why )
		{
			rim_state edge{ };
			if ( !measure_rim( sc, edge ) ) { why = "no_rim"; return false; }
			edge.air = sc.air;
			edge.start = sc.start;
			const float rad = sc.wall_yaw * ( std::numbers::pi_v<float> / 180.f );
			edge.along_x = std::cos( rad );
			edge.along_y = std::sin( rad );
			edge.accel = edge.air.air_accelerate * edge.air.max_speed * k_tick_f * 0.5f;
			const float far_coord = std::max(
				std::fabs( sc.ledge.normal_x ) > 0.001f ? std::fabs( edge.start.origin.x ) : 0.f,
				std::fabs( sc.ledge.normal_y ) > 0.001f ? std::fabs( edge.start.origin.y ) : 0.f );
			edge.least = std::max( ( std::nextafterf( far_coord, FLT_MAX ) - far_coord ) * 0.65f * 64.f, 0.003f );

			if ( on_edge( edge, edge.start ) )
			{
				ahead_plan best{ };
				for ( float more : { 1.f, 1.3f, 1.7f, 2.3f, 3.2f, 5.f, 8.f, 14.f, 24.f, 45.f } )
				{
					const auto ah = look_ahead( sc, edge, edge.start, edge.least * more, edge.least, 8 );
					if ( ah.held > best.held ) best = ah;
					if ( best.held >= 8 ) break;
				}
				const float cur_gap = gap_to_face( edge.start.origin, edge.air.mins, edge.air.maxs, sc.ledge.normal_x, sc.ledge.normal_y, edge.face );
				if ( best.held < 4 || cur_gap < 0.003f )
				{
					ahead_plan back{ };
					if ( recover_gap_back( sc, edge, edge.start, back ) )
					{
						out_plan = back.first;
						out_cut = back.cut;
						why = "back";
						return true;
					}
				}
				if ( best.held >= 1 )
				{
					out_plan = best.first;
					out_cut = 0.f;
					why = "hold";
					return true;
				}
				why = "lost_edge";
				return false;
			}

			air_player p = edge.start;
			air_move_plan first_plan{ };
			bool have_first = false;
			for ( int tick = 0; tick < 64 && std::chrono::steady_clock::now( ) < sc.deadline; ++tick )
			{
				const float half = edge.air.gravity * 0.5f * k_tick_f;
				const float gap = gap_to_face( p.origin, edge.air.mins, edge.air.maxs, sc.ledge.normal_x, sc.ledge.normal_y, edge.face );
				const float next_z = p.origin.z + ( p.velocity.z - half ) * k_tick_f + p.remainder;
				if ( p.origin.z - edge.top < 0.f ) { why = "under"; return false; }

				if ( next_z < edge.top + 0.04f )
				{
					if ( tick > 0 )
					{
						if ( gap > 0.1f || gap < -0.05f ) { why = "too_far"; return false; }
						if ( have_first ) { out_plan = first_plan; out_cut = 0.f; why = "approach"; return true; }
						why = "no_first";
						return false;
					}
					if ( gap < 0.0005f || gap > 0.0315f ) { why = "gap_miss"; return false; }
					ahead_plan best{ };
					for ( float into : { 0.08f, 0.1f, 0.06f, 0.12f, 0.05f, 0.15f, 0.04f, 0.19f, 0.03f, 0.24f, 0.02f, 0.32f, 0.45f, 0.65f, 0.9f, 1.2f } )
					{
						const auto ah = look_ahead( sc, edge, p, into, edge.least, 6 );
						if ( ah.held > best.held ) best = ah;
						if ( best.held >= 6 ) break;
					}
					for ( int k = 0; k < 120 && best.held < 4 && std::chrono::steady_clock::now( ) < sc.deadline; ++k )
					{
						const float u = std::fmod( 0.5f + float( k ) * 0.6180340f, 1.f );
						if ( k & 1 ) { edge.along_x = -edge.along_x; edge.along_y = -edge.along_y; }
						const auto ah = look_ahead( sc, edge, p, gap * ( 1.f + 7.f * u ), edge.least, 6 );
						if ( k & 1 ) { edge.along_x = -edge.along_x; edge.along_y = -edge.along_y; }
						if ( ah.held > best.held ) best = ah;
					}
					if ( best.held < 1 ) { why = "no_catch"; return false; }
					out_plan = best.first;
					out_cut = 0.f;
					why = "catch";
					return true;
				}

				const float away = p.velocity.x * sc.ledge.normal_x + p.velocity.y * sc.ledge.normal_y;
				float wx = 0.f, wy = 0.f;
				const air_move_plan plan = key_for( sc.ledge, edge, p, sc.view_yaw, away - speed_to_gap( gap - k_entry_gap ), wx, wy );
				if ( !have_first ) { first_plan = plan; have_first = true; }
				air_tick( edge.air, p, wx, wy, plan.left != 0.f ? 1.f : 0.f, sc.query, sc.context );
				if ( p.on_ground ) { why = "landed_sim"; return false; }
			}
			if ( have_first ) { out_plan = first_plan; out_cut = 0.f; why = "glide"; return true; }
			why = "timeout";
			return false;
		}
		std::atomic<bool> g_ps_surfing{ false };

		void publish_ps_visuals( search_ctx& sc, bool riding )
		{
			const float rad = sc.wall_yaw * ( std::numbers::pi_v<float> / 180.f );
			const float ax = std::cos( rad ), ay = std::sin( rad );
			const float nx = sc.ledge.normal_x, ny = sc.ledge.normal_y;
			const math::vector3 base{ sc.ledge.point.x, sc.ledge.point.y, sc.ledge.ledge_z };
			auto extent_along = [ & ]( float sign ) -> float {
				float dist = 16.f;
				for ( float d = 16.f; d <= 96.f; d += 16.f )
				{
					const math::vector3 top{ base.x + ax * sign * d - nx * 1.5f, base.y + ay * sign * d - ny * 1.5f, base.z + 3.f };
					const math::vector3 bot{ top.x, top.y, base.z - 3.f };
					const auto tr = sc.query( top, bot, { -0.125f, -0.125f, 0.f }, { 0.125f, 0.125f, 0.125f }, sc.context );
					if ( !tr || tr->all_solid || tr->fraction >= 1.f || tr->normal.z < sc.path.standable_normal ) break;
					dist = d;
				}
				return dist;
			};
			const float pos_ext = extent_along( 1.f );
			const float neg_ext = extent_along( -1.f );
			const math::vector3 a{ base.x - ax * neg_ext, base.y - ay * neg_ext, base.z + 0.25f };
			const math::vector3 b{ base.x + ax * pos_ext, base.y + ay * pos_ext, base.z + 0.25f };
			feedback::publish_ps_ledge( a, b, riding, sc.path.origin );
		}
	} // namespace

	bool pixel_surf::is_surfing( ) noexcept
	{
		return g_ps_surfing.load( std::memory_order_relaxed );
	}

	bool pixel_surf::on_create_move( velocity::game::native_command& command,
									  const velocity::game::command_layout& layout,
									  const velocity::game::command_functions& functions,
									  const contact_path& path,
									  std::uint64_t physical_buttons,
									  contact_trace query,
									  std::uintptr_t context,
									  const math::vector3& setup_base,
									  const math::vector3& validate_base )
	{
		using namespace velocity::game;
		static persistent_state st{ };
		const auto reset = [ & ]( ) -> bool {
			st.locked = false;
			st.hold = false;
			st.bracket = false;
			st.slips = 0;
			st.last_vz = 0.f;
			g_ps_surfing.store( false, std::memory_order_relaxed );
			feedback::clear_ps_ledge( );
			return false;
		};

		if ( !command.message.m_base || !query || !air_finite( path.origin ) || !air_finite( path.velocity ) ||
			 !air_finite( path.mins ) || !air_finite( path.maxs ) ||
			 !std::isfinite( path.gravity ) || path.gravity <= 0.f )
		{
			return reset( );
		}

		const bool continuous = ( context == st.pawn && command.number - st.last_cmd == 1 );
		if ( !continuous ) ( void )reset( );
		st.pawn = context;
		st.last_cmd = command.number;

		// Only engage while descending (vz <= 0) and not actively jumping off.
		static auto next_diag_log = std::chrono::steady_clock::time_point{ };
		if ( path.velocity.z > 0.f || ( ( physical_buttons & 2ull ) && st.slips > 0 ) )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( now >= next_diag_log )
			{
				next_diag_log = now + std::chrono::milliseconds( 500 );
				velocity::debug::log( "[pixelsurf] cmd=%d skip=%s vz=%.1f pos=(%.1f,%.1f,%.1f)",
					command.number, path.velocity.z > 0.f ? "rising" : "jump_off",
					path.velocity.z, path.origin.x, path.origin.y, path.origin.z );
			}
			return reset( );
		}

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		const auto raw_angles = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
		if ( !raw_angles || memory::safe_read<std::uintptr_t>( raw_angles ) != layout.angles_vtable )
		{
			return reset( );
		}
		const auto* va = base.viewangles( );
		if ( !va || !std::isfinite( va->y( ) ) )
		{
			return reset( );
		}
		const float view_yaw = va->y( );

		search_ctx sc{ };
		sc.query = query;
		sc.context = context;
		sc.path = path;
		sc.view_yaw = view_yaw;
		sc.deadline = std::chrono::steady_clock::now( ) + std::chrono::microseconds( static_cast<int>( k_budget_ms * 1000.0 ) );

		// Build AirModel rules from live convars/movement services.
		sc.air.mins = path.mins;
		sc.air.maxs = { path.maxs.x, path.maxs.y, 72.f };
		sc.air.gravity = path.gravity;
		sc.air.standable_normal = path.standable_normal;
		const auto cv = velocity::game::latest_convars( );
		sc.air.air_wishspeed = ( cv.air_max_wishspeed && *cv.air_max_wishspeed > 0.f ) ? *cv.air_max_wishspeed : 30.f;
		sc.air.air_accelerate = ( cv.air_acceleration && *cv.air_acceleration > 0.f ) ? *cv.air_acceleration : 12.f;
		sc.air.max_speed = 250.f;

		sc.start.origin = path.origin;
		sc.start.velocity = path.velocity;
		sc.start.ducked = path.maxs.z <= 55.f;
		sc.start.friction = air_friction_of( sc.start );
		sc.start.remainder = 0.f;

		if ( context )
		{
			static thread_local std::optional<std::uint32_t> off_ms, off_maxspd, off_rem, off_fric, off_duck;
			if ( !off_ms ) off_ms = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pMovementServices" ) );
			if ( !off_maxspd ) off_maxspd = systems::schemas::try_lookup( "CPlayer_MovementServices", fnv1a::runtime_hash( "m_flMaxspeed" ) );
			if ( !off_rem ) off_rem = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_flAccumulatedJumpError" ) );
			if ( !off_fric ) off_fric = systems::schemas::try_lookup( "CPlayer_MovementServices_Humanoid", fnv1a::runtime_hash( "m_flSurfaceFriction" ) );
			if ( !off_duck ) off_duck = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_bDucked" ) );
			if ( off_ms )
			{
				if ( const auto ms = memory::safe_read<std::uintptr_t>( context + *off_ms ); ms && *ms )
				{
					if ( off_maxspd )
						if ( const auto v = memory::safe_read<float>( *ms + *off_maxspd ); v && std::isfinite( *v ) && *v > 0.f )
							sc.air.max_speed = *v;
					if ( off_rem )
						if ( const auto v = memory::safe_read<float>( *ms + *off_rem ); v && std::isfinite( *v ) )
							sc.start.remainder = *v;
					if ( off_fric )
						if ( const auto v = memory::safe_read<float>( *ms + *off_fric ); v && std::isfinite( *v ) && *v > 0.f )
							sc.start.friction = *v;
					if ( off_duck )
						if ( const auto v = memory::safe_read<std::uint8_t>( *ms + *off_duck ); v && *v <= 1 )
							sc.start.ducked = ( *v != 0 );
				}
			}
		}

		find_ledge( sc, st );
		if ( !sc.ledge.found )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( now >= next_diag_log )
			{
				next_diag_log = now + std::chrono::milliseconds( 500 );
				velocity::debug::log( "[pixelsurf] cmd=%d skip=no_ledge vz=%.1f pos=(%.1f,%.1f,%.1f) tr_ok=%d tr_null=%d tr_solid=%d",
					command.number, path.velocity.z, path.origin.x, path.origin.y, path.origin.z,
					sc.traces_ok, sc.traces_null, sc.traces_solid );
			}
			return reset( );
		}

		const bool same = st.locked &&
			( sc.ledge.normal_x * st.normal_x + sc.ledge.normal_y * st.normal_y ) > 0.96f &&
			std::fabs( sc.ledge.ledge_z - st.ledge_z ) <= 2.f;
		if ( !same )
		{
			st.slips = 0;
			st.locked = false;
			st.hold = false;
			st.bracket = false;
		}

		// Track whether we are currently catching/riding the pixel edge.
		const float speed_2d = std::hypot( sc.start.velocity.x, sc.start.velocity.y );
		const float vz = sc.start.velocity.z;
		const float dz = sc.start.origin.z - sc.ledge.ledge_z;
		const bool beside = std::fabs( sc.ledge.gap - k_skin ) <= 1.f && dz >= -8.f && dz <= 2.f;
		if ( !beside )
			st.slips = 0;
		else if ( st.last_vz <= -40.f && vz >= st.last_vz + 20.f && vz >= -15.f && vz <= 2.f )
			st.slips = 1;
		else if ( speed_2d >= 5.f && ( st.slips < 1 ? ( vz >= -7.f && vz <= -6.f ) : ( vz >= -15.f && vz <= 2.f ) ) )
			st.slips = std::min( st.slips, 2 ) + 1;
		else
			st.slips = 0;
		st.last_vz = vz;

		float ref_yaw = view_yaw;
		if ( speed_2d >= 5.f )
			ref_yaw = std::atan2( sc.start.velocity.y, sc.start.velocity.x ) * ( 180.f / std::numbers::pi_v<float> );
		sc.wall_yaw = yaw_along( sc.ledge.normal_x, sc.ledge.normal_y, ref_yaw );
		const float into_yaw = std::atan2( -sc.ledge.normal_y, -sc.ledge.normal_x ) * ( 180.f / std::numbers::pi_v<float> );
		sc.side = air_wrap_yaw( sc.wall_yaw - into_yaw ) >= 0.f ? 1.f : -1.f;
		sc.slipping = beside && vz <= 0.5f && vz >= -8.f;
		sc.needed = sc.slipping ? 12 : 4;
		sc.wish_speed = sc.air.air_wishspeed;

		const float wall_rad = sc.wall_yaw * ( std::numbers::pi_v<float> / 180.f );
		sc.along = std::fabs( std::cos( wall_rad ) * sc.start.velocity.x + std::sin( wall_rad ) * sc.start.velocity.y );
		sc.max_angle = sc.along <= sc.wish_speed ? 90.f : std::min( asin_degrees( sc.wish_speed / sc.along ), 90.f );
		sc.min_angle = 0.f;
		if ( sc.wish_speed < sc.along )
		{
			const float over = std::max( sc.air.air_accelerate * sc.air.max_speed * k_tick_f * sc.start.friction - sc.wish_speed, 0.f );
			const float ang = sc.along <= over ? 90.25f : asin_degrees( over / sc.along );
			sc.min_angle = -std::min( ang, 90.f );
		}

		air_move_plan chosen{ };
		float chosen_cut = 0.f;
		const char* mode_tag = "findway";
		const char* steer_why = "";
		if ( steer_flat_ledge( sc, chosen, chosen_cut, steer_why ) )
		{
			st.hold = false;
			st.bracket = false;
			st.s = 0.f;
			mode_tag = steer_why;
		}
		else
		{
			chosen = find_way_fallback( sc, st, same );
			chosen_cut = 0.f;
			mode_tag = st.hold ? "findway_hold" : "findway_approach";
		}

		st.plan = chosen;
		st.plan_cut = chosen_cut;
		st.normal_x = sc.ledge.normal_x;
		st.normal_y = sc.ledge.normal_y;
		st.point = sc.ledge.point;
		st.ledge_z = sc.ledge.ledge_z;
		st.locked = true;

		const bool riding = ( st.slips > 0 ) || sc.slipping ||
			( std::strcmp( mode_tag, "hold" ) == 0 ) || ( std::strcmp( mode_tag, "back" ) == 0 ) ||
			( std::strcmp( mode_tag, "catch" ) == 0 );
		g_ps_surfing.store( riding, std::memory_order_relaxed );
		publish_ps_visuals( sc, riding );

		const bool use_subtick_angles = cv.subtick_movement_angles.value_or( true );
		static auto next_log = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now >= next_log )
		{
			next_log = now + std::chrono::milliseconds( 500 );
			velocity::debug::log( "[pixelsurf] cmd=%d mode=%s steer_why=%s gap=%.4f dz=%.2f vz=%.1f slips=%d duck=%d subtick=%d left=%.0f yaw=%.2f delta=%.2f cut=%.3f",
				command.number, mode_tag, steer_why, sc.ledge.gap, dz, vz, st.slips, int( sc.start.ducked ),
				int( use_subtick_angles ), chosen.left, chosen.yaw, air_wrap_yaw( chosen.yaw - view_yaw ), chosen_cut );
		}

		return apply_air_move_plan( command, layout, functions, view_yaw, chosen, chosen_cut,
			setup_base, validate_base, use_subtick_angles );
	}
} // namespace features::movement
