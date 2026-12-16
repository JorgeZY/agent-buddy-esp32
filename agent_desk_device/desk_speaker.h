#pragma once

extern "C" {
#include "desk_sound.h"
}

void speakerPinsLow();
bool speakerBegin();
void speakerSubmit(void *, desk_sound_command_t command);
int speakerError();
uint32_t speakerPlays();
