
// ================================================================================
// Package distributed via @imguisource_bot
// Channel ImGui Source: @ImGui_Source_FIXNEY
// Channel shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <pch/platform.hpp>
#include <external/xdraw/xdraw.hpp>
#include <utilities/threadpool/threadpool.hpp>
#include <filesystem>
#include <fstream>
#include <mutex>
namespace features::changer {

	class econ_item_system {
	public:
		enum class item_category : std::uint8_t {
			gun,
			knife,
			glove,
			agent,
			other
		};

		struct paint_kit {
			int id{ };
			std::string name{ };
			std::string desc_token{ };
			std::string name_token{ };
			std::string localized_name{ };
			float wear_min{ };
			float wear_max{ };
			bool legacy_model{ };
			std::uint8_t rarity{ };
		};

		struct item_def {
			std::int16_t def_index{ };
			std::string item_class{ };
			std::string name{ };
			std::string localized_name{ };
			std::string model_player{ };
			std::string image_inventory{ };
			int loadout_slot{ };
			std::uint32_t used_by_classes{ };
			item_category category{ };
			std::uint8_t rarity{ };

			[[nodiscard]] int team( ) const
			{
				if ( ( this->used_by_classes & 0xc ) == 0xc )
				{
					return 0;
				}

				if ( this->used_by_classes & 4 )
				{
					return 2;
				}

				if ( this->used_by_classes & 8 )
				{
					return 3;
				}

				return 0;
			}
		};

		struct skin_entry {
			std::int16_t def_index{ };
			int paint_kit_id{ };
		};

		struct skin_image {
			std::shared_ptr<xdraw::texture> srv{ };
			int width{ };
			int height{ };
		};

		[[nodiscard]] bool initialize( );

		[[nodiscard]] const std::vector<paint_kit>& paint_kits( ) const
		{
			return this->m_paint_kits;
		}
		[[nodiscard]] const std::vector<item_def>& item_defs( ) const
		{
			return this->m_item_defs;
		}

		[[nodiscard]] const std::vector<const item_def*>& knives( ) const
		{
			return this->m_knives;
		}
		[[nodiscard]] const std::vector<const item_def*>& gloves( ) const
		{
			return this->m_gloves;
		}
		[[nodiscard]] const std::vector<const item_def*>& agents( ) const
		{
			return this->m_agents;
		}
		[[nodiscard]] const std::vector<const item_def*>& guns( ) const
		{
			return this->m_guns;
		}
		[[nodiscard]] const std::vector<skin_entry>& skins( ) const
		{
			return this->m_skins;
		}

		[[nodiscard]] const item_def* find_def( std::int16_t def_index ) const;
		[[nodiscard]] const paint_kit* find_paint_kit( int id ) const;
		[[nodiscard]] const skin_image* get_skin_image( const std::string& image_inventory );
		[[nodiscard]] std::string inventory_image_for_model( const std::string& model_path ) const;
		[[nodiscard]] const skin_image* get_skin_image( std::int16_t def_index, int paint_kit_id );

		[[nodiscard]] int combined_rarity( std::int16_t def_index, int paint_kit_id ) const;

		void flush_skin_images( );
		void begin_image_frame( );

	private:
		enum class image_state : std::uint8_t {
			idle,
			loading,
			decoded,
			ready,
			failed
		};

		struct image_entry {
			skin_image image{ };
			std::uint64_t last_use{ };
			std::atomic<image_state> state{ image_state::idle };
			std::vector<std::vector<std::uint8_t>> mip_buffers{ };
			std::uint32_t width{ };
			std::uint32_t height{ };
			int format{ };
		};

		bool load_catalog( );

		void build_indices( );

		void build_skin_index( );

		void request_decode( const std::string& image_inventory );
		bool finalize_texture( image_entry& entry );

		[[nodiscard]] item_category classify( const char* item_class, int loadout_slot );
		[[nodiscard]] std::vector<std::byte> read_vpk( const std::string& path );
		[[nodiscard]] bool decode_vtex( std::span<const std::byte> data, image_entry& out );
		[[nodiscard]] std::string build_skin_image_path( const item_def* def, const paint_kit* pk ) const;

		std::vector<paint_kit> m_paint_kits{ };
		std::vector<item_def> m_item_defs{ };

		std::vector<const item_def*> m_knives{ };
		std::vector<const item_def*> m_gloves{ };
		std::vector<const item_def*> m_agents{ };
		std::vector<const item_def*> m_guns{ };
		std::vector<skin_entry> m_skins{ };

		std::unordered_map<std::int16_t, std::size_t> m_def_index_map{ };
		std::unordered_map<std::string, std::string> m_model_inventory_images{ };
		std::unordered_map<int, std::size_t> m_paint_kit_map{ };

		struct vpk_file_entry {
			std::uint16_t archive_index{ };
			std::uint32_t offset{ };
			std::uint32_t length{ };
			std::vector<std::byte> preload{ };
		};

		std::unordered_map<std::string, vpk_file_entry> m_vpk_index{ };
		bool m_vpk_indexed{ };
		std::uint64_t m_embedded_data_offset{ };
		std::vector<threadpool::job> m_jobs{ };
		std::uint64_t m_image_frame{ };
		std::filesystem::path m_vpk_directory{ };

		std::unordered_map<std::string, std::shared_ptr<image_entry>> m_image_cache{ };
		std::mutex m_image_mutex{ };

		std::unordered_map<std::uint16_t, std::ifstream> m_archive_handles{ };
		std::mutex m_vpk_mutex{ };
	};

	inline econ_item_system g_econ_item_system;
} // namespace features::changer
