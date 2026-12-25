
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/misc/impacts.hpp>
#include <core/systems/sound.hpp>
#include <core/settings.hpp>
#include <impact_audio.hpp>
#include <external/config.hpp>
#include <utilities/threadpool/threadpool.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <fstream>
#include <map>
#include <chrono>
#include <memory>
namespace features::misc {
	namespace {
		struct sample {
			SDL_AudioSpec spec{ };
			Uint8* bytes{ };
			Uint32 length{ };
			SDL_AudioStream* stream{ };
			threadpool::job loading;
			std::uint64_t touched{ };
			std::chrono::steady_clock::time_point next_open{ };
			~sample( )
			{
				if ( stream )
				{
					SDL_DestroyAudioStream( stream );
				}
				SDL_free( bytes );
			}
		};
		std::map<std::string, std::shared_ptr<sample>, std::less<>> cache;
		std::uint64_t touched{ };
		bool audio_ready{ };
		using sound_type = settings::misc::impacts::sound_type;

		bool open_stream( sample& data )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( !data.stream && now >= data.next_open )
			{
				data.next_open = now + std::chrono::seconds( 1 );
				if ( !audio_ready )
				{
					audio_ready = SDL_InitSubSystem( SDL_INIT_AUDIO );
				}
				if ( audio_ready )
				{
					data.stream =
						SDL_OpenAudioDeviceStream( SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &data.spec, nullptr, nullptr );
				}
				if ( data.stream && !SDL_ResumeAudioStreamDevice( data.stream ) )
				{
					SDL_DestroyAudioStream( data.stream );
					data.stream = nullptr;
				}
			}

			return data.stream != nullptr;
		}

		// The embedded clips are independent of the custom file cache.
		sample* embedded_sample( int type )
		{
			static sample koch, bratan, thunder, golda;
			sample* data{ };
			std::span<const Uint8> wav;
			switch ( static_cast<sound_type>( type ) )
			{
			case sound_type::koch:
				data = &koch;
				wav = impact_audio::koch;
				break;
			case sound_type::bratan:
				data = &bratan;
				wav = impact_audio::bratan;
				break;
			case sound_type::golda:
				data = &golda;
				wav = impact_audio::golda;
				break;
			case sound_type::thunder:
				data = &thunder;
				wav = impact_audio::thunder;
				break;
			default:
				return nullptr;
			}
			if ( !data->bytes )
			{
				auto* input = SDL_IOFromConstMem( wav.data( ), wav.size( ) );
				if ( !input || !SDL_LoadWAV_IO( input, true, &data->spec, &data->bytes, &data->length ) )
				{
					return nullptr;
				}
			}
			return data->length && open_stream( *data ) ? data : nullptr;
		}
	} // namespace
	std::filesystem::path impacts::custom_sounds_directory( )
	{
		const auto root = config::registry::directory( );
		return root.empty( ) ? root : root / "sounds";
	}
	bool impacts::valid_sound_filename( std::string_view name )
	{
		if ( name.size( ) < 5 || name.size( ) > 255 || name.front( ) == '.' )
		{
			return false;
		}
		if ( !std::all_of( name.begin( ), name.end( ), []( unsigned char c ) {
				 return c >= 32 && c != 127 && c != '/' && c != '\\';
			 } ) )
		{
			return false;
		}
		auto extension = std::string( name.substr( name.size( ) - 4 ) );
		std::transform( extension.begin( ), extension.end( ), extension.begin( ),
						[]( unsigned char c ) { return char( std::tolower( c ) ); } );
		return extension == ".wav";
	}
	std::vector<std::string> impacts::list_custom_sounds( )
	{
		std::vector<std::string> result;
		std::error_code error;
		const auto root = custom_sounds_directory( );
		if ( root.empty( ) )
		{
			return result;
		}

		std::filesystem::create_directories( root, error );
		for ( auto it = std::filesystem::directory_iterator( root, error );
			  !error && it != std::filesystem::directory_iterator{ }; it.increment( error ) )
		{
			const auto& entry = *it;
			const auto name = entry.path( ).filename( ).string( );
			std::error_code entry_error;
			if ( valid_sound_filename( name ) && std::filesystem::is_regular_file( entry.symlink_status( entry_error ) ) )
			{
				result.push_back( name );
			}
			if ( result.size( ) >= 1024 )
			{
				break;
			}
		}
		std::sort( result.begin( ), result.end( ) );
		return result;
	}
	bool impacts::prepare_custom_sound( std::string_view name )
	{
		if ( !valid_sound_filename( name ) )
		{
			return false;
		}
		auto found = cache.find( name );
		if ( found == cache.end( ) )
		{
			const auto root = custom_sounds_directory( );
			if ( root.empty( ) )
			{
				return false;
			}

			if ( cache.size( ) >= 16 )
			{
				auto oldest = cache.end( );
				for ( auto it = cache.begin( ); it != cache.end( ); ++it )
				{
					if ( it->second->loading.complete( ) &&
						 ( oldest == cache.end( ) || it->second->touched < oldest->second->touched ) )
					{
						oldest = it;
					}
				}
				if ( oldest == cache.end( ) )
				{
					return false;
				}
				cache.erase( oldest );
			}
			auto data = std::make_shared<sample>( );
			const auto path = root / name;
			data->loading = threadpool::run( [ data, path ] {
				std::error_code error;
				const auto status = std::filesystem::symlink_status( path, error );
				if ( error || !std::filesystem::is_regular_file( status ) )
				{
					return;
				}
				const auto size = std::filesystem::file_size( path, error );
				if ( error || size < 44 || size > 8 * 1024 * 1024 )
				{
					return;
				}
				std::vector<char> encoded( size );
				std::ifstream file( path, std::ios::binary );
				if ( !file.read( encoded.data( ), encoded.size( ) ) )
				{
					return;
				}
				if ( !SDL_LoadWAV_IO( SDL_IOFromConstMem( encoded.data( ), encoded.size( ) ), true, &data->spec,
									  &data->bytes, &data->length ) )
				{
					return;
				}
				if ( !data->length || data->length > 16 * 1024 * 1024 )
				{
					SDL_free( data->bytes );
					data->bytes = nullptr;
					data->length = 0;
				}
			} );
			found = cache.emplace( std::string( name ), data ).first;
		}
		auto& data = *found->second;
		data.touched = ++touched;
		const bool decoded = data.loading.complete( ) && data.bytes && data.length;
		return decoded && open_stream( data );
	}
	void impacts::prepare_sound( int type, std::string_view name )
	{
		if ( type == int( sound_type::custom ) )
		{
			( void )prepare_custom_sound( name );
		}
		else
		{
			( void )embedded_sample( type );
		}
	}
	bool impacts::play_sound( int type, float volume, std::string_view name )
	{
		if ( !std::isfinite( volume ) || volume < 0 || volume > 100 )
		{
			return false;
		}
		if ( type < int( sound_type::custom ) )
		{
			return systems::sound::play( type, volume );
		}
		sample* selected{ };
		if ( type == int( sound_type::custom ) )
		{
			const auto found = cache.find( name );
			if ( found != cache.end( ) && found->second->loading.complete( ) )
			{
				selected = found->second.get( );
			}
		}
		else
		{
			selected = embedded_sample( type );
		}
		if ( !selected )
		{
			return false;
		}
		auto& data = *selected;

		if ( !data.stream || !SDL_ClearAudioStream( data.stream ) ||
			 !SDL_SetAudioStreamGain( data.stream, volume / 100.f ) ||
			 !SDL_PutAudioStreamData( data.stream, data.bytes, data.length ) || !SDL_FlushAudioStream( data.stream ) )
		{
			return false;
		}
		return true;
	}
	void impacts::refresh_custom_sounds( )
	{
		cache.clear( );
	}
} // namespace features::misc
