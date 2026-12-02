#pragma once

// UNO R4: D9 melody, D10 bass, D11 arpeggio, D12 percussion.
void musicReserveTimers();
bool musicBegin();
void musicUpdate(); // Call regularly in loop(); prepares the next four bars.
void musicPlayResult(bool won); // Stop the song, play a short result cue, then stop.
void musicStop();
bool musicIsPlaying();
