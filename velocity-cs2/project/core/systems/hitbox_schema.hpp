
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <core/systems/schemas.hpp>
#include <array>
#include <optional>

namespace velocity::game {
	struct hitbox_schema_layout {
		std::uint32_t stride{}, mins{}, maxs{}, radius{}, shape{}, translation{}, index{};
	};
	// CHitBox is schema-backed in animationsystem; reject missing, overlapping,
	// out-of-class or unreasonably large descriptors before reading live models.
	inline std::optional<hitbox_schema_layout> decode_hitbox_schema(const systems::schema_class& type) {
		if (type.size < 16 || type.size > 4096) return {};
		struct field { const char* name; std::uint32_t width; std::uint32_t hitbox_schema_layout::*member; };
		constexpr std::array fields{
			field{"m_vMinBounds",12,&hitbox_schema_layout::mins}, field{"m_vMaxBounds",12,&hitbox_schema_layout::maxs},
			field{"m_flShapeRadius",4,&hitbox_schema_layout::radius}, field{"m_nShapeType",1,&hitbox_schema_layout::shape},
			field{"m_bTranslationOnly",1,&hitbox_schema_layout::translation}, field{"m_nHitBoxIndex",2,&hitbox_schema_layout::index}};
		hitbox_schema_layout out{}; out.stride=type.size;
		std::array<std::pair<std::uint32_t,std::uint32_t>,fields.size()> spans{};
		for (std::size_t i=0;i<fields.size();++i) {
			const auto& f=fields[i]; const auto it=type.fields.find(fnv1a::runtime_hash(f.name));
			if (it==type.fields.end() || it->second > type.size-f.width) return {};
			out.*f.member=it->second; spans[i]={it->second,it->second+f.width};
			for (std::size_t j=0;j<i;++j) if (spans[i].first<spans[j].second && spans[j].first<spans[i].second) return {};
		}
		return out;
	}
}
