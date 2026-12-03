#pragma once
// Boot chime and short UI beeps on the board's ES8311 codec + speaker amplifier (PA on GPIO46).
//
// Everything runs on one low-priority task. A missing speaker, a codec that does not answer on
// I2C, or any audio error only logs a line: it never blocks the display, touch or OBD.
// The I2S channel and codec are opened when a sound is requested and released a few seconds
// after the last one, so no audio DMA memory is held while the board is silent.
namespace sound {
// Volume 0..100 (0 = off; nothing is played). Steps of 10 from the SETUP page.
constexpr int DEFAULT_VOLUME = 50;
// Create the task. `bootChime` queues the boot chime once the task is up.
void start(int volume, bool bootChime);
void setVolume(int volume);
int volume();
void chime();  // Embedded startup cue, including its animation sync delay.
void beep();   // about 0.15 s single note (volume preview)
void stop();   // cancel queued/playing startup without blocking the caller
bool record(); // enqueue a microphone capture on the same task as playback
bool reply();  // enqueue the received assistant audio on the shared speaker
void thermal(bool high); // A high temperature alert can interrupt voice playback.
}
