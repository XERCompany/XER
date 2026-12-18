#include "xer_player_shared.h"

#include "xer_audio_player.h"

namespace XER::AndroidAudio {

XerAudioPlayer& SharedAudioPlayer() {
    static auto* player = new XerAudioPlayer();
    return *player;
}

}  // namespace XER::AndroidAudio
