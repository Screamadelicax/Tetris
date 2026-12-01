#pragma once

// UNO R4: D6 melody, D7 bass, D8 arpeggio, D9 percussion.
bool musicBegin();
void musicUpdate(); // Call regularly in loop(); prepares the next four bars.
void musicPlayResult(bool won); // Stop the song, play a short result cue, then stop.
void musicStop();
bool musicIsPlaying();
