
// ================================================================================
// Protected source: @imguisource_bot
// Official channels: t.me/ImGui_Source_FIXNEY & t.me/il2cpp_src
// ================================================================================

#include <core/features/changer/lobby.hpp>
#include <core/features/changer/econ_item_system.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <core/settings.hpp>
#include <external/nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <memory>

namespace features::changer {
	namespace {
		constexpr const char* apply_script = R"JS(
;(function(cfg){
 try {
  if(typeof GameStateAPI!=='undefined' && GameStateAPI.IsLocalPlayerPlayingMatch())return;
  var context=$.GetContextPanel(),root=context;while(root.GetParent())root=root.GetParent();
  var panel=context.FindChildTraverse('JsMainmenu_Vanity') || root.FindChildTraverse('JsMainmenu_Vanity');
  if(!panel || !panel.IsValid())return;
  var anims=typeof CharacterAnims!=='undefined'?CharacterAnims:null;
  var data=root.Data();
  if(data.velocityLobby && data.velocityLobby.version!==3){var old=data.velocityLobby;if(anims && anims.PlayAnimsOnPanel===old.wrapper)anims.PlayAnimsOnPanel=old.original;(old.events || []).forEach(function(entry){$.UnregisterForUnhandledEvent(entry[0],entry[1]);});delete data.velocityLobby;}
  if(!data.velocityLobby){
   var state=data.velocityLobby={version:3,signature:'',events:[],original:anims?anims.PlayAnimsOnPanel:null,cfg:cfg,native:null};
   state.copy=function(settings){var out={};Object.keys(settings).forEach(function(k){out[k]=settings[k];});return out;};
   state.local=function(settings){if(settings.isLocalPlayer===false)return false;return !settings.xuid || typeof MyPersonaAPI==='undefined' || String(settings.xuid)===String(MyPersonaAPI.GetXuid());};
   state.equip=function(settings){
    var out=state.copy(settings),c=state.cfg;
    var team=anims && anims.NormalizeTeamName?anims.NormalizeTeamName(out.team,true):(out.team==='t'?'t':'ct');team=team==='t'?'t':'ct';
    var key=String(InventoryAPI.GetItemDefinitionName(String(out.weaponItemId || '0')) || ''),skin=c.skins[key];
    if((key.indexOf('knife')>=0 || key==='weapon_bayonet') && c.knife)skin=c.knife;
    if(skin)out.weaponItemId=InventoryAPI.GetFauxItemIDFromDefAndPaintIndex(skin.def,skin.paint);
    if(c.gloves)out.glovesItemId=InventoryAPI.GetFauxItemIDFromDefAndPaintIndex(c.gloves.def,c.gloves.paint);
    var agent=c[team];if(agent.def)out.charItemId=InventoryAPI.GetFauxItemIDFromDefAndPaintIndex(agent.def,0);
    if(agent.model)out.modelOverride=agent.model;
    out.team=team;return out;
   };
   state.refreshEquipment=function(settings){
    var target=settings.panel;if(!target || !target.IsValid())return;
    target.SetActiveCharacter(settings.playeridx || 0);
    if(settings.weaponItemId)target.EquipPlayerWithItem(settings.weaponItemId);
    if(settings.glovesItemId)target.EquipPlayerWithItem(settings.glovesItemId);
   };
   state.apply=function(settings){
    settings.panel.SetActiveCharacter(settings.playeridx || 0);
    if(settings.charItemId)settings.panel.SetPlayerCharacterItemID(settings.charItemId);
    var model=settings.modelOverride || (typeof ItemInfo!=='undefined'?ItemInfo.GetModelPlayer(settings.charItemId):'');
    if(model)settings.panel.SetPlayerModel(model);
    state.refreshEquipment(settings);
   };
   state.wrapper=function(settings,dontStomp,deepCopy){
    if(settings && state.local(settings)){
     state.native=state.copy(settings);state.panel=settings.panel;
     var changed=state.equip(settings);state.signature=JSON.stringify([state.cfg,settings.team,settings.playeridx,settings.weaponItemId]);
     if(state.original)return state.original.call(anims,changed,dontStomp,deepCopy);
     return state.apply(changed);
    }
    if(state.original)return state.original.call(anims,settings,dontStomp,deepCopy);
   };
   if(anims)anims.PlayAnimsOnPanel=state.wrapper;
   ['ForceRestartVanity','MainMenuSwitchVanity','PanoramaComponent_Loadout_EquipSlotChanged','PanoramaComponent_GC_Hello'].forEach(function(name){
    var handle=$.RegisterForUnhandledEvent(name,function(){state.signature='';});state.events.push([name,handle]);
   });
  }
  var state=data.velocityLobby;state.cfg=cfg;
  if(anims && anims.PlayAnimsOnPanel!==state.wrapper){state.original=anims.PlayAnimsOnPanel;anims.PlayAnimsOnPanel=state.wrapper;state.signature='';}
  var nativeSettings=typeof ItemInfo!=='undefined'?ItemInfo.GetOrUpdateVanityCharacterSettings():null;
  if(!nativeSettings && typeof LoadoutAPI!=='undefined'){
   var team=GameInterfaceAPI.GetSettingString('ui_vanitysetting_team')==='t'?'t':'ct';
   var slot=GameInterfaceAPI.GetSettingString('ui_vanitysetting_loadoutslot_'+team);
   nativeSettings={team:team,charItemId:LoadoutAPI.GetItemID(team,'customplayer'),weaponItemId:LoadoutAPI.GetItemID(team,slot),glovesItemId:LoadoutAPI.GetItemID(team,'clothing_hands')};
  }
  if(!nativeSettings)return;
  var settings=state.copy(nativeSettings);
  if(state.native){settings.playeridx=state.native.playeridx;settings.xuid=state.native.xuid;}
  settings.isLocalPlayer=true;settings.panel=panel;
  var signature=JSON.stringify([cfg,settings.team,settings.playeridx,settings.weaponItemId]);
  if(state.panel===panel && state.signature===signature){state.refreshEquipment(state.equip(settings));return;}
  panel.SetActiveCharacter(settings.playeridx || 0);
  state.wrapper(settings,false,false);
 }catch(error){$.Msg('[velocity lobby] '+String(error));}
})()JS";
		constexpr const char* cleanup_script = R"JS(
;(function(){try{
 var root=$.GetContextPanel();while(root.GetParent())root=root.GetParent();var state=root.Data().velocityLobby;if(!state)return;
 state.events.forEach(function(entry){$.UnregisterForUnhandledEvent(entry[0],entry[1]);});
 if(typeof CharacterAnims!=='undefined' && CharacterAnims.PlayAnimsOnPanel===state.wrapper)CharacterAnims.PlayAnimsOnPanel=state.original;
 delete root.Data().velocityLobby;
 var panel=root.FindChildTraverse('JsMainmenu_Vanity');if(panel && panel.IsValid() && typeof ItemInfo!=='undefined'){var settings=ItemInfo.GetOrUpdateVanityCharacterSettings();if(settings){var copy=state.copy(settings);copy.panel=panel;copy.playeridx=state.native?state.native.playeridx:0;panel.SetActiveCharacter(copy.playeridx || 0);if(state.original)state.original.call(CharacterAnims,copy);else state.apply(copy);}}
}catch(error){$.Msg('[velocity lobby cleanup] '+String(error));}})();
)JS";
	}

	void lobby_changer::publish( const std::string& ct_model, const std::string& t_model )
	{
		using clock = std::chrono::steady_clock;
		const clock::time_point now = clock::now( );
		if ( now < this->next_publish ) return;
		this->next_publish = now + std::chrono::milliseconds( 250 );

		nlohmann::json cfg{ { "skins", nlohmann::json::object( ) } };
		const settings::changer::agent_selection_field& agents = settings::g_changer.agents;
		for ( const int team : { 3, 2 } )
		{
			const std::int16_t requested = team == 3 ? agents.ct_def : agents.t_def;
			const econ_item_system::item_def* def = requested ? g_econ_item_system.find_def( requested ) : nullptr;
			const std::int16_t definition = def && def->category == econ_item_system::item_category::agent && ( !def->team( ) || def->team( ) == team ) ? requested : 0;
			cfg[ team == 3 ? "ct" : "t" ] = { { "def", definition }, { "model", team == 3 ? ct_model : t_model } };
		}
		for ( const std::pair<const std::int16_t, settings::changer::applied_skin>& entry : settings::g_changer.skins.data )
		{
			const econ_item_system::item_def* def = g_econ_item_system.find_def( entry.first );
			if ( !def ) continue;
			const nlohmann::json item{ { "def", entry.first }, { "paint", entry.second.paint_kit_id } };
			if ( def->category == econ_item_system::item_category::glove )
			{
				if ( !cfg.contains( "gloves" ) ) cfg[ "gloves" ] = item;
			}
			else if ( def->category == econ_item_system::item_category::knife )
			{
				if ( !cfg.contains( "knife" ) ) cfg[ "knife" ] = item;
			}
			else if ( def->category == econ_item_system::item_category::gun )
			{
				cfg[ "skins" ][ def->name ] = item;
				cfg[ "skins" ][ def->item_class ] = item;
			}
		}

		const bool empty = cfg[ "skins" ].empty( ) && !cfg.contains( "knife" ) && !cfg.contains( "gloves" ) &&
			cfg[ "ct" ][ "def" ] == 0 && cfg[ "t" ][ "def" ] == 0 && cfg[ "ct" ][ "model" ] == "" && cfg[ "t" ][ "model" ] == "";
		const std::string script = empty ? std::string{ cleanup_script } : std::string{ apply_script } + cfg.dump( ) + ");";
		const std::shared_ptr<const std::string> previous = this->published.load( std::memory_order_acquire );
		if ( !previous || *previous != script )
			this->published.store( std::make_shared<const std::string>( script ), std::memory_order_release );
	}

	void lobby_changer::update( )
	{
		using clock = std::chrono::steady_clock;
		const clock::time_point now = clock::now( );
		if ( now < this->next_update ) return;
		this->next_update = now + std::chrono::milliseconds( 250 );
		const std::shared_ptr<const std::string> config = this->published.load( std::memory_order_acquire );
		if ( !config ) return;

		const bool cleanup = *config == cleanup_script;
		if ( cleanup && !this->applied ) return;
		if ( velocity::game::panorama_scripts::run_main_menu( *config ) ) this->applied = !cleanup;
	}
}
