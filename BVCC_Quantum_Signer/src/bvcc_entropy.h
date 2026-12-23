#pragma once
#include <stdint.h>
#include <stddef.h>
namespace bvcc_entropy {
// 100 rolls of one d6 (about 258 bits by themselves) and 15 s of touch,
// mixed with the hardware RNG. The touch input's entropy is being measured (NIST SP 800-90B);
// until then it is not credited.
constexpr size_t DICE_ROLLS = 100;
constexpr uint32_t MIN_SAMPLES = 600;
constexpr uint64_t TARGET_US = 15000000ULL;
enum State { IDLE, DICE, TOUCH, COMPLETE, REVIEW, ERROR_STATE };
State status();
bool clear();
bool begin();
size_t rolls();
uint8_t lastRoll();
bool addRoll(uint8_t n);
bool undoRoll();
bool startTouch(uint64_t now);
// valid means contact within capture area; x/y/z are before pixel calibration.
bool sample(bool valid, int x, int y, int z, uint64_t now);
uint64_t activeUs();
uint32_t samples();
// Commitment is public; raw inputs are never accessible until irreversible discard.
struct Reveal { uint8_t hw[32], dice[DICE_ROLLS], touch[32]; };
bool commitment(uint8_t out[32]);
bool finish(uint8_t out[32]); // COMPLETE -> REVIEW, one time only
bool accept();              // REVIEW -> IDLE, erase all sources
bool discard(Reveal &out);  // REVIEW -> IDLE, erase sources before returning

}
