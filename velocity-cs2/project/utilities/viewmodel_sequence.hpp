
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#pragma once
#include <utilities/model_animation.hpp>
#include <utilities/vpk_catalog.hpp>
#include <mutex>
#include <optional>
#include <algorithm>

namespace native_preview {
	struct viewmodel_clip {
		model_animation::clip motion;
		model_animation::rig weapon;
		viewmodel_clip(const std::filesystem::path& root, const std::string& path, const std::string& expected)
			: motion(model_animation::data(root,path))
		{
			const auto data=model_animation::data(root,path);
			if (data.value("m_skeleton",std::string{})!=expected || !motion.weapon || motion.weapon_skeleton.empty())
				throw std::runtime_error("incompatible viewmodel animation");
			weapon=model_animation::rig::nm(model_animation::data(root,motion.weapon_skeleton));
			if (motion.weapon->tracks.size()!=weapon.names.size()) throw std::runtime_error("incompatible weapon animation");
		}
	};
	struct viewmodel_sequence {
		model_animation::rig character;
		std::string skeleton;
		std::shared_ptr<const viewmodel_clip> idle, draw, inspect;
	};
	inline std::shared_ptr<const viewmodel_sequence> load_viewmodel_sequence(const std::filesystem::path& root, const std::string& weapon_path)
	{
		static std::mutex mutex;
		static std::unordered_map<std::string,std::vector<std::string>> cache;
		std::vector<std::string> files;
		{
			std::lock_guard lock(mutex);
			auto& list=cache[root.generic_string()];
			if (list.empty()) {
				vpk_catalog::archive archive(root);
				for (const auto& [name,entry]:archive.entries)
					if (name.starts_with("animation/anims/viewmodel/") && name.ends_with(".vnmclip_c")) list.push_back(name.substr(0,name.size()-2));
				std::sort(list.begin(), list.end());
			}
			files=list;
		}
		auto model=std::filesystem::path(weapon_path);
		auto token=model.parent_path().filename().string();
		if (token=="knife") {
			token=model.stem().string();
			if (token.starts_with("weapon_knife_")) token.erase(0,13);
			else if (token.starts_with("weapon_")) token.erase(0,7);
			if (token=="knife" || token=="knife_t") token="_default_knife";
			else if (token=="m9_bayonet") token="m9";
			else if (token=="survival_bowie") token="bowie";
			else if (token=="gypsy_jackknife") token="navaja";
			else if (token=="widowmaker") token="talon";
		}
		if (token=="ak47") token="ak";
		if (token=="knife_default_ct") token="_default_knife";
		if (token=="m4a1_silencer") token="m4a4";
		if (token=="usp_silencer") token="hkp2000";
		std::set<std::string> folders;
		for (const auto& file:files) {
			const auto folder=std::filesystem::path(file).parent_path();
			const auto name=folder.filename().string();
			if (name==token || name.ends_with("_"+token)) folders.insert(folder.generic_string());
		}
		if (folders.size()!=1) throw std::runtime_error("viewmodel animation folder missing or ambiguous: "+token);
		const auto folder=*folders.begin()+"/";
		auto choose=[&](std::initializer_list<std::string_view> prefixes)->std::string {
			for (auto prefix:prefixes) for (const auto& file:files) {
				if (!file.starts_with(folder)) continue;
				const auto name=std::string_view(file).substr(folder.size());
				if (name.starts_with(prefix) && name.find('+')==name.npos && name.find("activity")==name.npos && name.find("slide_back")==name.npos && name.find("_draw")==name.npos) return file;
			}
			return {};
		};
		const auto idle_path=choose({"idle_","idle1_"});
		if (idle_path.empty()) throw std::runtime_error("viewmodel idle unavailable: "+token);
		const auto json=model_animation::data(root,idle_path);
		const auto skeleton=json.value("m_skeleton",std::string{});
		if (!skeleton.starts_with("animation/skeletons/characters/")) throw std::runtime_error("invalid viewmodel skeleton");
		auto result=std::make_shared<viewmodel_sequence>(); result->skeleton=skeleton;
		result->character=model_animation::rig::nm(model_animation::data(root,skeleton));
		result->idle=std::make_shared<viewmodel_clip>(root,idle_path,skeleton);
		if (result->idle->motion.tracks.size()!=result->character.names.size()) throw std::runtime_error("incompatible viewmodel skeleton");
		for (auto [path,slot]:{std::pair{choose({"draw_","draw1_"}), &result->draw},std::pair{choose({"lookat01_","lookat_","inspect_"}), &result->inspect}}) {
			if (path.empty()) continue;
			try { auto clip=std::make_shared<viewmodel_clip>(root,path,skeleton); if (clip->motion.tracks.size()==result->character.names.size()) *slot=std::move(clip); } catch (...) {}
		}
		return result;
	}
}
