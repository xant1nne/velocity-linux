#pragma once
#include <core/features/combat/hitchance.hpp>
#include <core/features/combat/autostop.hpp>
#include <core/features/combat/shot_angles.hpp>

#include <core/systems/entities.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/hitboxes.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/tracing.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/features/combat/fire_delay.hpp>
#include <core/features/combat/shot_evaluation.hpp>
#include <core/features/combat/shot_geometry.hpp>
#include <core/settings.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/memory/memory.hpp>

namespace velocity::game {
	struct trace_line_batch;
}

namespace xdraw {
	class draw_list;
}

#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace features::combat {

	class shared {
	public:
		class lagcomp {
		public:
			struct record {
				std::uintptr_t pawn{ 0 };
				std::uint32_t pawn_handle{ 0 };
				std::uintptr_t game_scene_node{ 0 };
				std::uintptr_t bone_cache{ 0 };
				int bone_count{ 0 };

				velocity::game::bone_data bones[ 128 ]{ };
				velocity::game::bone_data bones_backup[ 128 ]{ };

				math::vector3 origin{ }, rotation{ }, velocity{ };
				std::uint32_t flags{ 0 };

				float simulation_time{ 0.0f };
				std::optional<float> received_time;
				int tick{ 0 };
				bool valid{ false };
				bool was_valid{ false };
				bool is_applied{ false };
				bool extrapolated{ false };
				// Set when the entity moves >64u..512u on the same scene node (LC break),
				// preserving previous kinematics across the stale-record flush.
				bool broke_lc{ false };
				// Set on true spawn/map teleport (>512u jump) where extrapolation must not run.
				bool teleported{ false };
				bool has_prev_kinematics{ false };
				math::vector3 prev_velocity{ };
				float prev_sim_time{ 0.0f };
				// Exact CS2 render/interpolation clock captured alongside bone_cache so
				// backtrack restores the identical pose the client aimed at.
				struct captured_render_clock {
					bool valid{ false };
					int render_tick{ 0 };
					float render_frac{ 0.f };
					bool has_render_tick{ false };
					bool has_render_frac{ false };
					std::optional<proto::interpolation_info_cl> cl_interp;
					std::optional<proto::interpolation_info> sv_interp0;
					std::optional<proto::interpolation_info> sv_interp1;
				};
				captured_render_clock render_clock{ };
				// Refreshed from a non-dormant pawn in this command callback.
				// Its network simulation time can stop advancing while it stands still.
				bool current_pose{ false };

				bool setup( std::uintptr_t pawn );
				[[nodiscard]] bool is_valid( ) const;

				void apply( );
				void restore( );
			};

			[[nodiscard]] static bool is_time_valid( float simulation_time );

			struct visual_record {
				float simulation_time{ 0.0f };
				int tick{ 0 };
				math::vector3 origin{ };
				std::array<velocity::game::bone_data, 128> bones{ };
				int bone_count{ 0 };
			};

			struct extrapolation_data {
				math::vector3 origin{ }, velocity{ }, obb_mins{ }, obb_maxs{ };
				std::uint32_t flags{ 0 };
				float sim_time{ 0.0f }, direction{ 0.0f };
			};

			// Call run and record accessors only from the command callback.
			void run( const velocity::game::native_command* cmd = nullptr );

			[[nodiscard]] record* get_oldest_valid( std::uintptr_t pawn );
			[[nodiscard]] record* get_oldest_was_valid( std::uintptr_t pawn );
			[[nodiscard]] std::optional<visual_record> get_oldest_was_valid_visual( std::uintptr_t pawn ) const;
			[[nodiscard]] std::vector<record*> get_valid_records( std::uintptr_t pawn );
			[[nodiscard]] std::array<velocity::game::bone_data, 128> get_skeleton( const record& record ) const;

			[[nodiscard]] std::optional<record> extrapolate( std::uintptr_t pawn );
			bool predict_movement( extrapolation_data& data, std::uintptr_t skip_entity, float gravity, float standable_normal ) const;

		private:
			// Owned by the command callback; record pointers stay valid until the next run().
			struct target_history {
				record live{};
				std::deque<record> updates;
			};
			std::unordered_map<std::uintptr_t, target_history> m_records{ };
		};

		class penetration {
		public:
			struct weapon_data {
				bool valid{};
				float damage{ 0.0f };
				float penetration{ 0.0f };
				float range_modifier{ 0.0f };
				float range{ 0.0f };
				float armor_ratio{ 0.0f };
				float headshot_multiplier{ 0.0f };
			};

			struct damage_scales {
				float ct_head{ 1.0f };
				float t_head{ 1.0f };
				float ct_body{ 1.0f };
				float t_body{ 1.0f };
			};

			struct run_context {
				bool damage_known{};
				std::array<hitbox_geometry,20> geometry{};
				int geometry_count{};
				math::vector3 bounds_min{}, bounds_max{};
				bool has_bounds{};
				std::uintptr_t target_pawn{ 0 };
				int target_armor{ 0 };
				int target_team{ 0 };
				bool has_helmet{ false };
				bool require_native_penetration{ false };
				std::optional<velocity::game::native_bullet_context> native_trace;
				damage_scales scales{ };
				float armor_ratio{ 0.0f };
				float headshot_multiplier{ 0.0f };
				velocity::game::hitbox_set hitboxes{ };
				lagcomp::record* record{ nullptr };
			};

			struct result {
				float damage{ 0.0f };
				int hitbox{ -1 };
				int hitgroup{ -1 };
				bool penetrated{ false };

			};

			void prepare( std::uintptr_t weapon_vdata, std::uintptr_t weapon );

			[[nodiscard]] run_context prepare_target( std::uintptr_t target_pawn, lagcomp::record* record, const velocity::game::hitbox_set* hitboxes = nullptr ) const;
			[[nodiscard]] bool refresh_target_damage( run_context& context ) const;
			// A zero-damage result is a measured miss/block; nullopt is unavailable.
			[[nodiscard]] std::optional<result> evaluate( const math::vector3& start, const math::vector3& end, const run_context& ctx, std::uintptr_t local_pawn, int local_team, std::uint64_t mask = 0x1c3003, std::uint8_t layer = 4, float minimum_damage = 0.f, int required_hitgroup = -1, velocity::game::trace_line_batch* line_batch = nullptr, bool trace_world = true, bool confirm_live_hit = false ) const;
			[[nodiscard]] bool run( const math::vector3& start, const math::vector3& end, const run_context& ctx, std::uintptr_t local_pawn, int local_team, result& out, std::uint64_t mask = 0x1c3003, std::uint8_t layer = 4, float minimum_damage = 0.f, int required_hitgroup = -1, velocity::game::trace_line_batch* line_batch = nullptr ) const;
			[[nodiscard]] bool can( const math::vector3& start, const math::vector3& direction, float& out_damage, const velocity::game::local_player& local ) const;
			[[nodiscard]] float get_max_damage( int hitgroup, int target_armor, bool has_helmet, int target_team ) const;
			[[nodiscard]] float scale_native_damage( float damage, int hitgroup, const run_context& context ) const;
			[[nodiscard]] const weapon_data& get_weapon_data( ) const { return this->m_weapon_data; }

		private:
			[[nodiscard]] std::optional<float> trace_damage( const math::vector3& start, const math::vector3& end, std::uintptr_t skip, std::uintptr_t target, bool& penetrated, std::uint64_t mask = 0x1c3003, std::uint8_t layer = 4, const run_context* context = nullptr, int hitgroup = 0, float minimum_damage = 0.f, int local_team = 0, const math::vector3* target_point = nullptr, velocity::game::trace_line_batch* line_batch = nullptr, int* actual_hitgroup = nullptr ) const;
			void scale_damage( int hitgroup, int armor, bool has_helmet, int team, float armor_ratio, float headshot_multiplier, const damage_scales& scales, float& damage ) const;
			weapon_data m_weapon_data{ };
		};

		class shoot_history {
		public:
			struct ring_entry {
				int tick{ 0 };
				float fraction{ 0.0f };
				math::vector3 position{ };
			};

			struct eye_candidate {
				math::vector3 position{ };
			};

			struct eye_candidates {
				eye_candidate entries[ 2 ]{ };
				int count{ 0 };
			};

			void snapshot( std::uintptr_t local_pawn, std::uintptr_t weapon_services, velocity::game::native_command* command );
			[[nodiscard]] eye_candidates get_candidates( ) const;
			[[nodiscard]] bool has_data( ) const { return this->m_count > 0; }
			[[nodiscard]] int client_tick( ) const { return this->m_client_tick; }
			[[nodiscard]] float client_tick_frac( ) const { return this->m_client_tick_frac; }
			[[nodiscard]] int server_tick( ) const { return this->m_server_tick; }
			[[nodiscard]] int count( ) const { return this->m_count; }
			[[nodiscard]] int oldest_tick( ) const { return this->m_count > 0 ? this->m_entries[ 0 ].tick : -1; }
			[[nodiscard]] int newest_tick( ) const { return this->m_count > 0 ? this->m_entries[ this->m_count - 1 ].tick : -1; }

		private:
			ring_entry m_entries[ 32 ]{ };
			int m_count{ 0 };
			int m_client_tick{ 0 };
			float m_client_tick_frac{ 0.0f };
			int m_server_tick{ 0 };
		};

		struct context {
			std::uintptr_t weapon{ 0 };
			std::uintptr_t weapon_services{ 0 };
			std::uintptr_t weapon_vdata{ 0 };
			std::uint32_t weapon_type{ 0 };
			std::uint16_t item_def_idx{ 0 };
			int num_bullets{ 1 };
			float recoil_index{ 0.0f };
			int current_tick{ 0 };
			int ticks_since_land{ 0 };
			float current_time{ 0.0f };
			float weapon_max_speed{ 250.0f };
			float range{ 8192.0f };
			bool is_jump_scouting{ false };
			bool is_scoped{ false };
			bool valid{ false };

			float inaccuracy{ 0.0f };
			float spread{ 0.0f };
		};

		void update( );
		void invalidate_if_needed( );

		[[nodiscard]] context& ctx( ) { return this->m_ctx; }
		[[nodiscard]] penetration& pen( ) { return this->m_pen; }
		[[nodiscard]] lagcomp& lc( ) { return this->m_lc; }
		[[nodiscard]] shoot_history& sh( ) { return this->m_sh; }

		[[nodiscard]] bool autowalling( ) const { return this->m_autowalling; }
		[[nodiscard]] lagcomp::record* current_autowall_record( ) const { return this->m_current_autowall_record; }

		[[nodiscard]] int& last_shoot_tick( ) { return this->m_last_shoot_tick; }
		[[nodiscard]] float& last_fire_time( ) { return this->m_last_fire_time; }

		[[nodiscard]] std::optional<velocity::game::spread_pattern> calculate_pattern( int seed, float accuracy, float spread, float recoil_index, int item_def_idx, int num_bullets, std::optional<int> mode = {} ) const;
		[[nodiscard]] math::vector2 calculate_spread( int seed, float accuracy, float spread, float recoil_index, int item_def_idx, int num_bullets ) const;
		[[nodiscard]] math::vector3 get_aim_punch( std::uintptr_t local_pawn ) const;
		// nullopt means the estimate is unavailable, not a measured 0% chance.
		[[nodiscard]] std::optional<float> calculate_hitchance( const math::vector3& shoot_position, const math::vector3& aim_angle, const velocity::game::hitbox_entry& hitbox, const velocity::game::bone_data& bone, float inaccuracy, float spread, int samples = hitchance::samples ) const;
		[[nodiscard]] std::optional<math::vector3> find_spread_correction( const math::vector3& aim_angle, int tick, const math::vector3& punch ) const;
		[[nodiscard]] std::optional<math::vector3> find_spread_correction( const math::vector3& aim_angle, int tick, float inaccuracy, float spread, float recoil, const std::optional<math::vector3>& punch = {} ) const;
		[[nodiscard]] math::vector3 get_eye_position( std::uintptr_t local_pawn ) const;
		[[nodiscard]] math::vector3 get_shoot_position( ) const;
		[[nodiscard]] math::vector3 get_interpolated_shoot_position( std::uintptr_t local_pawn, bool newest = false ) const;
		[[nodiscard]] int calculate_stop_ticks( const math::vector3& velocity, float max_speed, std::uintptr_t local_pawn ) const;
		[[nodiscard]] float get_spread( ) const;
		[[nodiscard]] float get_inaccuracy( bool update_accuracy_penalty ) const;
		[[nodiscard]] float get_inaccuracy_at_velocity( std::uintptr_t local_pawn, const math::vector3& velocity ) const;
		[[nodiscard]] float get_air_inaccuracy( float vertical_speed, float jump_initial, float jump_apex ) const;
		[[nodiscard]] bool can_shoot( velocity::game::native_command* cmd, std::uintptr_t local_controller, bool check_next_attack = true ) const;
		[[nodiscard]] bool is_max_accuracy( float inaccuracy ) const;

		bool ray_vs_capsule( const math::vector3& ray_origin, const math::vector3& ray_dir, const math::vector3& capsule_a, const math::vector3& capsule_b, float radius, float& out_fraction ) const;

		static void apply_backtrack( proto::input_history_entry& entry, const lagcomp::record& rec, int target_ent_index );

	private:
		context m_ctx{ };
		penetration m_pen{ };
		lagcomp m_lc{ };
		shoot_history m_sh{ };

		inline static thread_local bool m_autowalling{ false };
		inline static thread_local lagcomp::record* m_current_autowall_record{ nullptr };

		int m_last_shoot_tick{ 0 };
		float m_last_fire_time{ -1.0f };
		std::uint64_t m_cooldown_owner{};
		std::uint32_t m_cooldown_weapon{};
	};

	inline shared g_shared{ };

	class rage {
	public:
		void on_create_move( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage, std::optional<math::vector3> shot_pose = {} );
		void on_render( xdraw::draw_list& draw_list );
		void publish_force_shot_binds( );

		[[nodiscard]] bool should_stop( ) const noexcept { return this->m_should_stop; }
		[[nodiscard]] bool is_firing_this_tick( ) const noexcept { return this->m_firing_this_tick; }
		void confirm_fire( bool committed );
		[[nodiscard]] bool hides_shot() const { return m_firing_this_tick && m_pending_angles && m_pending_angles->hidden; }
		[[nodiscard]] const std::optional<shot_angle_pair>& pending_angles() const { return m_pending_angles; }
		[[nodiscard]] std::uint64_t pending_attack() const { return m_pending_attack; }
		[[nodiscard]] shot_decision decision() const { return m_decision; }
		[[nodiscard]] bool is_cocking_revolver( ) const noexcept { return this->m_revolver_cock_ticks > 0; }
		[[nodiscard]] bool should_release_duck_for_shot( ) const noexcept { return this->m_release_duck_for_shot; }
		[[nodiscard]] bool duckpeek_wants_reduck( ) const noexcept { return this->m_duckpeek_reduck; }
		void clear_duckpeek_reduck( ) noexcept { this->m_duckpeek_reduck = false; }

		static constexpr auto k_max_lagcomp_records{ 16 };
		static constexpr auto k_max_scan_records{ 6 };

	private:
		std::optional<math::vector3> m_shot_pose;
		void run_command( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage );

		struct aim_context {
			math::vector3 view_angles{ };
			math::vector3 velocity{ };

			float predicted_inaccuracy{ 0.0f };
			float mp_inaccuracy{ 0.0f };
			float standing_eye_delta{ 0.0f };
			float spread{ 0.0f };

			float weapon_max_speed{ 250.0f };
			float accurate_threshold{ 85.0f };
			bool on_ground{ true };
			bool is_scoped{ false };
		};


		struct candidate {
			std::uintptr_t pawn{ 0 };
			int health{ 0 };
			int armor{ 0 };
			float min_damage{ 0.0f };
			std::array<shared::lagcomp::record*, k_max_scan_records> records{ };
			std::array<std::shared_ptr<shared::penetration::run_context>, k_max_scan_records> penetration_contexts{ };
			std::optional<velocity::game::hitbox_set> hitboxes;
			std::uintptr_t hitbox_scene{};
			int record_count{ 0 };
		};

		struct scan_hit {
			math::vector3 position{ };
			math::vector3 aim_angle{ };
			float damage{ 0.0f };
			float minimum_damage{ 1.f };
			std::shared_ptr<const shared::penetration::run_context> penetration_context;
			float score{ 0.0f };
			float fov{ 0.0f };
			int hitbox_index{ -1 };
			int hitgroup{ -1 };
			int bone_index{ -1 };
			velocity::game::hitbox_entry hitbox{ };
			bool is_center{ false };
			bool penetrated{ false };
			bool pre_traced_direct{ false };
			bool is_backstab{ false };
			std::size_t geometry_index{};
			int attack_type{ 0 };
			shared::shoot_history::eye_candidate source_eye{ };

			std::uintptr_t pawn{ 0 };
			int health{ 0 };
			shared::lagcomp::record* record{ nullptr };
		};

		struct target {
			scan_hit hit{ };
			std::uintptr_t weapon{};
			float hitchance{ 0.0f };
			float eval_inaccuracy{ -1.0f };
			shot_distribution_key eval_key{};
			float score{ 0.0f };
			shot_rank rank{};
			std::optional<shot_probability> evaluation;
			bool valid{ false };

			[[nodiscard]] bool is_lethal( ) const noexcept
			{
				return this->hit.damage >= static_cast<float>( this->hit.health );
			}
		};

		struct knife_info {
			bool can_slash{ false };
			bool can_stab{ false };
			bool charged{ false };
			float armor_ratio{ 0.0f };
		};

		[[nodiscard]] aim_context build_context( velocity::game::native_command* cmd, const velocity::game::local_player& local ) const;
		[[nodiscard]] std::optional<autostop::stop_prediction> predict_stop( const aim_context& ctx, const math::vector3& current_eye, const velocity::game::local_player& local ) const;
		[[nodiscard]] std::vector<candidate> gather_candidates( const velocity::game::local_player& local, float max_distance_sq = 0.0f, const aim_context* ctx = nullptr ) const;

		void run_gun( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local, bool allow_fire = true );
		void run_taser( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local );
		void run_knife( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local );
		void auto_revolver( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local );

		[[nodiscard]] std::vector<scan_hit> scan_players( const math::vector3& eye, float inaccuracy, const aim_context& ctx, std::vector<candidate>& candidates ) const;
		[[nodiscard]] std::vector<scan_hit> scan_player( const math::vector3& eye, float inaccuracy, const aim_context& ctx, candidate& cand, int record_index ) const;
		[[nodiscard]] bool trace_scan_point( scan_hit& hit ) const;
		[[nodiscard]] target refine_best( std::vector<target>& ranked, float inaccuracy, float spread, bool force, bool gate_only = false ) const;
		[[nodiscard]] target refine_aim_point( const target& original, const aim_context& ctx, float inaccuracy, float spread ) const;
		[[nodiscard]] std::vector<target> rank_targets( const aim_context& ctx, const std::vector<scan_hit>& hits, float inaccuracy ) const;
		[[nodiscard]] std::optional<shot_probability> assess_shot( const scan_hit& hit, const math::vector3& angles,
			float inaccuracy, float spread, bool trace_world, std::optional<int> fixed_seed = {}, bool confirm_live_hit = false,
			std::optional<int> successes_needed = {}, bool stop_on_success = true ) const;
		[[nodiscard]] float get_standing_inaccuracy( const velocity::game::local_player& local, const aim_context& ctx ) const;

		[[nodiscard]] std::vector<scan_hit> scan_taser( const math::vector3& eye, const aim_context& ctx, std::vector<candidate>& candidates, const velocity::game::local_player& local ) const;

		[[nodiscard]] knife_info get_knife_info( const velocity::game::local_player& local ) const;
		[[nodiscard]] std::vector<scan_hit> scan_knife( const math::vector3& eye, const aim_context& ctx, const knife_info& info, std::vector<candidate>& candidates, const velocity::game::local_player& local ) const;

		bool fire_gun( velocity::game::native_command* cmd, const target& tgt, bool force_available, const math::vector3& shoot_eye, const velocity::game::local_player& local, bool allow_fire = true );
		void fire_melee( velocity::game::native_command* cmd, const target& tgt, const velocity::game::local_player& local );

		[[nodiscard]] std::vector<math::vector3> generate_multipoints( const velocity::game::hitbox_entry& hitbox, const math::vector3& center, const math::quaternion& bone_rot, float pointscale, const math::vector3& shoot_pos, float inaccuracy, bool compact = false ) const;
		[[nodiscard]] bool should_stop_movement( const aim_context& ctx ) const;
		[[nodiscard]] float get_min_damage( const settings::combat::ragebot::weapon_group& config, int target_health, bool override_active ) const;
		[[nodiscard]] float get_knife_damage( float raw, int armor, float armor_ratio ) const;
		[[nodiscard]] velocity::game::trace_result trace_taser_hit( const math::vector3& origin, const math::vector3& forward, float range, std::uintptr_t target_pawn, std::uintptr_t local_pawn ) const;
		[[nodiscard]] velocity::game::trace_result trace_knife_hit( const math::vector3& origin, const math::vector3& forward, float reach, std::uintptr_t target_pawn, std::uintptr_t local_pawn ) const;

		enum class penetration_crosshair_state : std::uint8_t {
			unavailable,
			blocked,
			penetrable
		};

		void update_penetration_crosshair( const velocity::game::local_player& local );
		void draw_penetration_crosshair( xdraw::draw_list& draw_list ) const;

		shot_decision m_decision{shot_decision::idle};
		mutable int m_unavailable_samples{};
		mutable float m_diag_best_hc{};
		mutable float m_diag_required_hc{};
		mutable float m_diag_inacc{};
		mutable float m_diag_speed{};
		mutable int m_diag_ranked{};
		mutable int m_diag_world_evals{};
		mutable int m_diag_seed_rejects{};
		mutable int m_diag_geometry_evals{};
		mutable int m_diag_pilot_rejects{};
		mutable int m_diag_line_probes{};
		velocity::game::trace_line_batch* m_scan_line_batch{};
		std::optional<velocity::game::native_bullet_context> m_scan_native_trace;
		std::uintptr_t m_scan_shooter{};
		int m_scan_team{};
		std::optional<int> m_scan_weapon_mode;
		bool m_scan_engine_no_spread{};
		mutable std::chrono::steady_clock::time_point m_scan_deadline{};
		mutable std::chrono::steady_clock::time_point m_geometry_deadline{};
		mutable bool m_scan_deferred{};
		std::size_t m_scan_offset{};
		[[nodiscard]] bool scan_time_remaining( bool geometry = false ) const;
		int m_pending_shot_tick{};
		float m_pending_shot_time{};
		bool m_pending_melee{};
		std::optional<shot_angle_pair> m_pending_angles;
		std::uint64_t m_pending_attack{};
		struct pending_onshot {
			std::uintptr_t pawn{};
			std::uint32_t handle{};
			int command{}, count{};
			std::array<velocity::game::bone_data,128> bones{};
		};
		std::optional<pending_onshot> m_pending_onshot;
		std::uintptr_t m_scope_weapon{};
		std::chrono::steady_clock::time_point m_next_scope{};
		bool m_should_stop{ false };
		bool m_firing_this_tick{ false };
		fire_delay m_fire_delay;
		std::chrono::steady_clock::time_point m_next_delay_scan{};
		bool m_release_duck_for_shot{ false };
		bool m_duckpeek_reduck{ false };

		std::uint8_t m_knife_attack{ 0 };
		bool m_zeus_fired{ false };

		int m_revolver_cock_ticks{ 0 };
		bool m_revolver_target_viable{ false };
		bool m_revolver_shot_viable{ false };
		bool m_revolver_secondary{ false };
		std::atomic<std::uint32_t> m_force_shot_binds{};
		std::atomic<penetration_crosshair_state> m_penetration_crosshair_state{ penetration_crosshair_state::unavailable };
		std::atomic<bool> m_pen_has_surface{ false };
		std::atomic<float> m_pen_nx{ 0.0f }, m_pen_ny{ 0.0f }, m_pen_nz{ 0.0f }, m_pen_plane_d{ 0.0f }, m_pen_dist{ 0.0f };

		std::vector<shared::lagcomp::record> m_extrapolated_records{ };

		struct debug_point {
			math::vector3 position{ };
			int hitbox_index{ -1 };
			bool is_center{ false };
		};

		mutable std::vector<debug_point> m_debug_points{ };
		std::vector<debug_point> m_published_debug_points{ };
		mutable std::mutex m_debug_mtx{ };
	};

	inline rage g_rage{ };

} // namespace features::combat
