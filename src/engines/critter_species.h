// ZERO-OS — the CRITTER bestiary: vocal tracts and call gestures as data.
//
// A species is an organ, a tract with the mouth closed and open, and a few
// phrases. A phrase is a run of syllables with the mood range it belongs to; a
// syllable is a gesture: how pitch, mouth, loudness and roughness move during
// one breath. Figures follow published field recordings and bioacoustics data
// (fundamentals, call lengths, pulse rates), rounded and then tuned by eye on
// spectrograms; tests/test_nature.cpp pins the ones that identify an animal.
#pragma once

#include "dsp/creature_voice.h"

#include <cstdint>

namespace zero::critter {

struct Syllable {
    float ms, gapMs;             // duration, silence after it
    float p0, p1, p2, mid;       // pitch start / middle / end in semitones over the species' note, position of the middle
    float attack, release;       // fractions of the duration
    float m0, m1, m2;            // mouth, 0 closed .. 1 wide open
    float level;
    float rough;                 // 0 regular .. 0.35 subharmonic .. 1 chaotic
    float breath;                // 0 pure voice .. 0.5 equal noise .. 1 only noise
    float pulse0, pulse1;        // rate of the pulse gate at start and end, Hz (0 = off)
    float pulseAm, pulseFm;      // its depth in loudness (0..1) and pitch (semitones)
    float duty;                  // sounding share of a pulse
    float twin;                  // second source level
    float hold;                  // where a held key keeps the gesture
};

struct Phrase {
    const Syllable* syllables;
    std::uint8_t count;
    std::uint8_t main;           // the syllable that sustains
    std::uint8_t repeatMin, repeatMax;
    float moodLo, moodHi;
    float breathSeconds;         // lung capacity: a held key stretches the main syllable by up to this minus 0.45
    float restSeconds;           // pause before the next phrase at medium chatter
};

struct Species {
    const char* name;
    float note;                  // natural reference pitch (MIDI)
    dsp::Organ organ;
    float open;                  // folds: open quotient at rest; syrinx: second harmonic
    float tiltHz;
    float jitter;
    float closedHz[4], openHz[4];
    float closedGain[4], openGain[4];
    float q[4];
    float direct;                // sound that does not pass the tract
    float track;                 // 1: the tract is tuned to the tone, as birds do
    float twinSemis;             // interval of the second source
    float vibHz, vibSemis;
    float arousal;               // semitones from calm to furious
    float vary;                  // semitones between one call and the next
    bool endless;                // no breath to run out of (insects)
    std::uint8_t sing;           // phrase used by the melodic modes
    const Phrase* phrases;
    std::uint8_t phraseCount;
};

using dsp::Organ;

//    ms   gap    p0    p1    p2  mid   att  rel   m0   m1   m2  lvl  rough breath pul0 pul1 am  fm  duty twin hold

// --- birds -------------------------------------------------------------------
constexpr Syllable kBirdWarble[] = {
    {130,  45,    4,   11,    3, .40, .15, .30, .4, .8, .5, 0.9, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {100,  35,   13,    7,    9, .50, .15, .30, .5, .8, .5, 0.8, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {210,  55,    3,    6,    1, .45, .12, .25, .4, .9, .4, 1.0, .00, .02,  28,  28, .3, 3,  1,  0, .5},
    { 85,  40,   15,   17,   10, .30, .15, .35, .6, .9, .5, 0.8, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {120,  60,    6,    0,    8, .50, .15, .30, .5, .7, .5, 0.9, .00, .02,   0,   0, 0,  0,  1, .5, .5}};
constexpr Syllable kBirdChirp[] = {{70, 48, 15, 7, 0, .40, .10, .35, .8, .7, .3, 1, .00, .02, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kBirdSweep[] = {{110, 62, 0, 4, 13, .50, .20, .25, .3, .6, .9, 1, .00, .02, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kBirdTrill[] = {
    {150,  50,   10,   10.5,  9, .50, .15, .25, .5, .8, .5, 0.8, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {900, 120,    6,    8,    5, .50, .12, .18, .5, .9, .6, 1.0, .00, .02,  19,  26, .95, 5, .8, 0, .5}};
constexpr Syllable kBirdTeacher[] = {
    { 85,  28,   13,   13.5, 12, .50, .15, .30, .6, .8, .6, 0.8, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {120,  70,    6,    7,    4, .40, .12, .35, .5, .9, .5, 1.0, .00, .02,   0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kBirdWhistle[] = {
    {420, 110,    6.5,  7,    7, .30, .15, .25, .4, .9, .5, 1.0, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    { 90,  70,   12,   14,    9, .40, .15, .30, .5, .8, .5, 0.7, .00, .02,   0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kBirdBuzz[] = {{260, 85, 3, 4, 2, .50, .10, .25, .4, .8, .4, .9, .12, .05, 58, 66, .7, 1.5, .9, .8, .5}};
constexpr Syllable kBirdChip[] = {{38, 90, 13, 16, 5, .30, .12, .45, .6, .9, .4, .9, .00, .02, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kBirdAlarm[] = {{46, 42, 9, 12, 6, .35, .10, .45, .7, 1, .5, 1, .45, .15, 0, 0, 0, 0, 1, .4, .4}};
constexpr Phrase kBirdPhrases[] = {
    {kBirdWhistle, 2, 0, 1, 2, .00, .70, .5, .55}, {kBirdWarble, 5, 2, 1, 2, .10, .85, .4, .6},
    {kBirdChirp, 1, 0, 4, 8, .20, .95, .2, .5},    {kBirdSweep, 1, 0, 3, 5, .15, .90, .2, .5},
    {kBirdTrill, 2, 1, 1, 1, .20, .90, .9, .6},    {kBirdTeacher, 2, 1, 3, 5, .15, .90, .2, .55},
    {kBirdBuzz, 1, 0, 2, 3, .25, .95, .3, .5},     {kBirdChip, 1, 0, 1, 3, .00, .45, .1, .5},
    {kBirdAlarm, 1, 0, 5, 11, .80, 1.0, .1, .35}};

constexpr Syllable kCuckoo[] = {
    {150,  85,    .3,   0,   -.2, .40, .15, .35, .4, .6, .4, 0.9, .00, .03,   0,   0, 0,  0,  1,  0, .5},
    {250,   0,  -3.9,  -4,   -4.6, .40, .12, .40, .3, .5, .3, 1.0, .00, .03,   0,   0, 0,  0,  1,  0, .5}};
constexpr Phrase kCuckooPhrases[] = {{kCuckoo, 2, 1, 1, 1, .00, 1.0, .6, .85}};

constexpr Syllable kOwlHoots[] = {
    {340, 160,   -1,    0,   -1, .40, .20, .40, .2, .4, .2, 0.7, .00, .06,   0,   0, 0,  0,  1,  0, .5},
    {120,  70,    0,    1,    0, .40, .20, .40, .2, .4, .2, 0.7, .00, .06,   0,   0, 0,  0,  1,  0, .5},
    {720, 330,   -1,    1,   -1, .35, .18, .35, .2, .5, .2, 1.0, .00, .06,   0,   0, 0,  0,  1,  0, .5},
    {340, 230,   -1,   -.3,  -1.5, .40, .20, .40, .2, .4, .2, 0.8, .00, .06, 0,   0, 0,  0,  1,  0, .5},
    {380,   0,   -1,   -.3,  -2.5, .40, .20, .45, .2, .4, .1, 0.8, .00, .06, 0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kOwlTremolo[] = {{1300, 0, 7, 8, 3, .30, .20, .30, .2, .4, .2, .9, .00, .06, 13, 15, .85, .8, 1, 0, .5}};
constexpr Syllable kOwlShriek[] = {{1100, 0, 21, 26, 19, .30, .10, .25, .4, 1, .5, 1, .80, .55, 0, 0, 0, 0, 1, .5, .5}};
constexpr Phrase kOwlPhrases[] = {{kOwlHoots, 5, 2, 1, 1, .00, .85, 1.2, 1.6}, {kOwlTremolo, 1, 0, 1, 2, .20, .70, 1, 1.4},
                                  {kOwlShriek, 1, 0, 1, 2, .82, 1.0, .8, 1.0}};

constexpr Syllable kCaw[] = {{300, 210, -3, 2, -4, .30, .07, .35, .4, 1, .4, 1, .62, .24, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kCrowSoft[] = {{170, 190, -5, -2, -8, .30, .08, .45, .2, .6, .2, .8, .30, .20, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kCrowRattle[] = {{520, 200, -4, -3, -5, .50, .10, .25, .3, .5, .3, .8, .40, .20, 28, 24, 1, 0, .5, 0, .5}};
constexpr Syllable kCrowAngry[] = {{210, 95, 0, 4, -1, .30, .05, .30, .6, 1, .6, 1, .85, .30, 0, 0, 0, 0, 1, .3, .4}};
constexpr Phrase kCrowPhrases[] = {{kCaw, 1, 0, 2, 4, .15, .80, .5, .9}, {kCrowSoft, 1, 0, 1, 3, .00, .35, .3, 1.1},
                                   {kCrowRattle, 1, 0, 1, 2, .20, .60, .5, 1.0}, {kCrowAngry, 1, 0, 4, 8, .72, 1.0, .3, .5}};

constexpr Syllable kGullLong[] = {
    {620, 120,   -6,    6,   -4, .45, .12, .30, .3, 1, .4, 1.0, .18, .08,   0,   0, 0,  0,  1,  0, .45},
    {300,  70,   -2,    8,   -3, .35, .08, .35, .4, 1, .4, 1.0, .15, .08,   0,   0, 0,  0,  1,  0, .40},
    {270,  70,   -2,    7,   -4, .35, .08, .35, .4, 1, .4, 0.9, .15, .08,   0,   0, 0,  0,  1,  0, .40},
    {250,  75,   -3,    6,   -5, .35, .08, .35, .4, .9, .4, 0.8, .15, .08,  0,   0, 0,  0,  1,  0, .40},
    {240,   0,   -4,    4,   -7, .35, .08, .40, .4, .8, .3, 0.7, .15, .08,  0,   0, 0,  0,  1,  0, .40}};
constexpr Syllable kGullMew[] = {{750, 200, -3, 3, -7, .40, .15, .35, .3, .8, .2, .9, .08, .08, 0, 0, 0, 0, 1, 0, .45}};
constexpr Syllable kGullKek[] = {{95, 75, 2, 7, 0, .30, .08, .45, .5, 1, .4, 1, .40, .15, 0, 0, 0, 0, 1, 0, .4}};
constexpr Phrase kGullPhrases[] = {{kGullLong, 5, 0, 1, 1, .20, .90, .8, 1.0}, {kGullMew, 1, 0, 1, 2, .00, .50, .9, 1.2},
                                   {kGullKek, 1, 0, 4, 7, .70, 1.0, .1, .5}};

constexpr Syllable kCrow4[] = { // cock-a-doodle-doo
    {160,  50,   -2,    1,   -1, .40, .10, .35, .3, .8, .3, 0.8, .10, .08,   0,   0, 0,  0,  1,  0, .4},
    {130,  40,    4,    6,    5, .50, .10, .35, .4, .8, .4, 0.8, .10, .08,   0,   0, 0,  0,  1,  0, .4},
    {290,  35,    6,   10,    9, .40, .10, .30, .5, 1, .5, 0.9, .12, .08,    0,   0, 0,  0,  1,  0, .5},
    {1200,  0,   10,   12,    0, .38, .06, .40, .7, 1, .3, 1.0, .18, .10,    0,   0, 0,  0,  1,  0, .4}};
constexpr Syllable kCluck[] = {{75, 170, -4, -1, -7, .30, .08, .50, .3, .7, .2, .8, .10, .10, 0, 0, 0, 0, 1, 0, .35}};
constexpr Syllable kBokAw[] = {
    { 70, 120,   -4,   -1,   -6, .30, .08, .50, .3, .7, .2, 0.7, .10, .10,   0,   0, 0,  0,  1,  0, .35},
    { 70, 110,   -4,    0,   -6, .30, .08, .50, .3, .7, .2, 0.7, .10, .10,   0,   0, 0,  0,  1,  0, .35},
    {330, 260,   -1,   11,    2, .45, .08, .35, .3, 1, .4, 1.0, .35, .12,    0,   0, 0,  0,  1,  0, .45}};
constexpr Phrase kRoosterPhrases[] = {{kCrow4, 4, 3, 1, 1, .30, .85, .9, 2.0}, {kCluck, 1, 0, 3, 7, .00, .35, .1, .8},
                                      {kBokAw, 3, 2, 1, 3, .70, 1.0, .3, .5}};

constexpr Syllable kQuack[] = {{175, 105, 0, 2.5, -4, .30, .06, .40, .15, 1, .1, 1, .16, .10, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kQuackSoft[] = {{120, 160, -3, -1, -5, .30, .08, .45, .1, .5, .1, .8, .10, .10, 0, 0, 0, 0, 1, 0, .4}};
constexpr Phrase kDuckPhrases[] = {{kQuack, 1, 0, 3, 6, .20, 1.0, .5, .9}, {kQuackSoft, 1, 0, 1, 4, .00, .40, .2, .8}};

// --- mammals -----------------------------------------------------------------
constexpr Syllable kMeow[] = {{780, 0, 0, 5, -3, .38, .14, .35, .0, 1, .1, 1, .05, .04, 0, 0, 0, 0, 1, 0, .42}};
constexpr Syllable kMeowLong[] = {{1150, 0, -2, 7, -5, .45, .12, .35, .0, .9, .0, 1, .10, .04, 0, 0, 0, 0, 1, 0, .45}};
constexpr Syllable kMrrow[] = {
    {240,   0,   -9,   -5,   -2, .60, .20, .10, .0, .1, .2, 0.6, .05, .08,  26,  30, .75, 1, 1, 0, .5},
    {330,   0,   -2,    5,    1, .40, .10, .40, .2, .8, .1, 0.9, .05, .04,   0,   0, 0,  0,  1,  0, .45}};
constexpr Syllable kPurr[] = { // out and in, both at about 25 pulses a second
    {1100, 60,  -52,  -52,  -53, .50, .20, .20, .1, .2, .1, 0.8, .10, .40,   0,   0, 0,  0,  1,  0, .5},
    { 900, 60,  -50,  -50,  -51, .50, .25, .25, .3, .4, .3, 0.6, .10, .45,   0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kYowl[] = {{1500, 0, -2, 6, -4, .40, .10, .25, .2, 1, .3, 1, .55, .10, 0, 0, 0, 0, 1, .4, .45}};
constexpr Syllable kHiss[] = {{850, 0, 0, 0, 0, .50, .05, .40, .5, .8, .6, .9, .20, .98, 0, 0, 0, 0, 1, 0, .4}};
constexpr Phrase kCatPhrases[] = {{kMeow, 1, 0, 1, 2, .15, .75, 1.0, 1.3}, {kMeowLong, 1, 0, 1, 1, .30, .80, 1.2, 1.6},
                                  {kMrrow, 2, 1, 1, 1, .10, .50, .5, 1.2}, {kPurr, 2, 0, 2, 4, .00, .16, 1, .06},
                                  {kYowl, 1, 0, 1, 1, .72, 1.0, 1.5, .8}, {kHiss, 1, 0, 1, 1, .85, 1.0, .8, .6}};

constexpr Syllable kBark[] = {{190, 170, -3, 6, -8, .28, .05, .60, .2, 1, .15, 1, .42, .20, 0, 0, 0, 0, 1, 0, .35}};
constexpr Syllable kWoof[] = {
    {110,  70,   -7,   -2,  -10, .30, .06, .60, .1, .6, .1, 0.7, .30, .25,   0,   0, 0,  0,  1,  0, .35},
    {200, 260,   -4,    5,   -9, .28, .05, .60, .2, 1, .15, 1.0, .40, .20,   0,   0, 0,  0,  1,  0, .35}};
constexpr Syllable kWhimper[] = {{330, 170, 15, 20, 13, .40, .20, .40, .0, .2, .0, .6, .02, .10, 0, 0, 0, 0, 1, 0, .45}};
constexpr Syllable kGrowl[] = {
    {1500, 40,  -27,  -25,  -27, .50, .20, .10, .1, .3, .2, 0.8, .72, .25,   0,   0, 0,  0,  1,  0, .5},
    { 170, 130,  -3,    7,   -8, .28, .05, .60, .3, 1, .2, 1.0, .65, .25,    0,   0, 0,  0,  1,  0, .35},
    { 180, 220,  -3,    7,   -9, .28, .05, .60, .3, 1, .2, 1.0, .65, .25,    0,   0, 0,  0,  1,  0, .35}};
constexpr Phrase kDogPhrases[] = {{kBark, 1, 0, 1, 3, .22, .85, .3, .7}, {kWoof, 2, 1, 1, 2, .25, .75, .3, .9},
                                  {kWhimper, 1, 0, 1, 3, .00, .24, .4, .7}, {kGrowl, 3, 0, 1, 1, .78, 1.0, 1.5, .4}};

constexpr Syllable kHowl[] = {{3300, 0, -9, 6, -5, .22, .10, .30, .1, .5, .05, 1, .02, .04, 0, 0, 0, 0, 1, 0, .38}};
constexpr Syllable kHowlBreak[] = {
    { 700,  0,  -10,   -1,    0, .55, .20, .06, .1, .3, .3, 0.7, .02, .04,   0,   0, 0,  0,  1,  0, .5},
    {2700,  0,    7,    8,   -4, .30, .05, .32, .4, .5, .05, 1.0, .02, .04,  0,   0, 0,  0,  1,  0, .35}};
constexpr Syllable kSnarl[] = {{900, 90, -21, -17, -22, .40, .12, .25, .3, .7, .3, 1, .80, .30, 0, 0, 0, 0, 1, 0, .45}};
constexpr Phrase kWolfPhrases[] = {{kHowl, 1, 0, 1, 1, .00, .85, 3.0, 1.6}, {kHowlBreak, 2, 1, 1, 1, .15, .85, 2.0, 1.6},
                                   {kSnarl, 1, 0, 2, 3, .86, 1.0, .8, .4}};

constexpr Syllable kMoo[] = {{1750, 0, -3, 5, 1, .55, .12, .28, .0, .75, .25, 1, .08, .05, 0, 0, 0, 0, 1, 0, .55}};
constexpr Syllable kMooLow[] = {{1100, 0, -2, 0, -3, .50, .20, .35, .0, .05, .0, .8, .08, .05, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kMooHigh[] = {
    { 450,  0,    0,    3,    5, .60, .15, .05, .0, .2, .5, 0.7, .10, .05,   0,   0, 0,  0,  1,  0, .5},
    {1200,  0,    8,   13,    4, .35, .05, .35, .6, 1, .3, 1.0, .30, .10,    0,   0, 0,  0,  1, .2, .4}};
constexpr Phrase kCowPhrases[] = {{kMoo, 1, 0, 1, 1, .10, .80, 1.6, 2.0}, {kMooLow, 1, 0, 1, 2, .00, .30, 1.0, 1.6},
                                  {kMooHigh, 2, 1, 1, 1, .70, 1.0, 1.4, 1.2}};

constexpr Syllable kBaa[] = {{950, 0, 0, 1.5, -2, .30, .06, .28, .3, 1, .7, 1, .16, .08, 8.5, 9.5, .55, .7, 1, 0, .45}};
constexpr Syllable kBaaShort[] = {{480, 0, 1, 2, -2, .30, .08, .35, .1, .9, .4, 1, .14, .08, 9, 10, .5, .7, 1, 0, .4}};
constexpr Phrase kSheepPhrases[] = {{kBaa, 1, 0, 1, 2, .10, 1.0, 1.0, 1.3}, {kBaaShort, 1, 0, 1, 2, .00, .60, .5, 1.1}};

constexpr Syllable kMeh[] = {{820, 0, 3, 2, -2, .25, .05, .25, .5, 1, .8, 1, .22, .08, 15, 13, .75, 1.6, 1, 0, .4}};
constexpr Syllable kGoatScream[] = {{900, 0, 6, 12, 5, .30, .05, .25, .6, 1, .7, 1, .55, .12, 0, 0, 0, 0, 1, .3, .4}};
constexpr Phrase kGoatPhrases[] = {{kMeh, 1, 0, 1, 3, .00, .85, .8, 1.1}, {kGoatScream, 1, 0, 1, 2, .78, 1.0, 1.2, .8}};

constexpr Syllable kGrunt[] = {{170, 110, -6, -3, -8, .35, .10, .45, .0, .3, .0, .9, .55, .35, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kOink[] = {
    { 90,   0,   -5,   -2,    0, .50, .12, .10, .0, .2, .4, 0.7, .50, .30,   0,   0, 0,  0,  1,  0, .5},
    {210, 190,    6,   20,   15, .55, .08, .40, .5, .9, .2, 1.0, .35, .12,   0,   0, 0,  0,  1,  0, .45}};
constexpr Syllable kSqueal[] = {{850, 90, 27, 33, 26, .35, .06, .20, .6, 1, .6, 1, .48, .12, 0, 0, 0, 0, 1, .5, .4}};
constexpr Phrase kPigPhrases[] = {{kGrunt, 1, 0, 2, 5, .00, .65, .3, .7}, {kOink, 2, 1, 1, 3, .25, .85, .4, .8},
                                  {kSqueal, 1, 0, 1, 3, .75, 1.0, 1.0, .4}};

constexpr Syllable kWhinny[] = {
    { 260,  0,    0,    8,   14, .50, .15, .05, .2, .6, .9, 0.7, .10, .10,   0,   0, 0,  0,  1, .3, .5},
    {1250,  0,   15,   13,    1, .40, .04, .20, 1, .9, .4, 1.0, .12, .10,   13,  10, .55, 2.5, 1, .5, .4},
    { 480,  0,   -1,   -6,  -14, .40, .05, .45, .3, .2, .1, 0.6, .20, .20,  10,   9, .85, 1, 1, .2, .5}};
constexpr Syllable kNicker[] = {{800, 0, -21, -18, -23, .40, .15, .35, .0, .15, .0, .9, .15, .20, 11, 9, .85, 1, 1, 0, .5}};
constexpr Syllable kSnort[] = {{620, 0, -30, -30, -34, .40, .06, .60, .2, .4, .2, .9, .40, .97, 24, 17, .85, 0, .9, 0, .3}};
constexpr Phrase kHorsePhrases[] = {{kWhinny, 3, 1, 1, 1, .20, 1.0, 1.0, 1.8}, {kNicker, 1, 0, 1, 1, .00, .35, .6, 1.2},
                                    {kSnort, 1, 0, 1, 2, .10, .70, .2, 1.2}};

constexpr Syllable kHeeHaw[] = {
    {560,  40,   16,   20,   17, .50, .12, .15, .5, .8, .6, 0.8, .30, .45,   0,   0, 0,  0,  1, .4, .5},
    {640,  70,    2,    3,   -3, .40, .05, .25, .8, 1, .5, 1.0, .48, .10,    0,   0, 0,  0,  1,  0, .45}};
constexpr Phrase kDonkeyPhrases[] = {{kHeeHaw, 2, 1, 2, 5, .00, 1.0, .8, 1.6}};

constexpr Syllable kLionRoar[] = {
    { 700,  0,   -5,   -1,    2, .60, .30, .04, .0, .3, .7, 0.6, .45, .12,   0,   0, 0,  0,  1,  0, .5},
    {1500, 420,   3,    6,   -7, .35, .04, .40, .8, 1, .15, 1.0, .68, .16,   0,   0, 0,  0,  1, .2, .4}};
constexpr Syllable kLionGrunt[] = {{420, 480, -3, 1, -9, .30, .08, .50, .3, .7, .1, .9, .62, .22, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kLionMoan[] = {{1300, 0, -6, -2, -8, .40, .20, .40, .0, .35, .0, .9, .35, .15, 0, 0, 0, 0, 1, 0, .45}};
constexpr Phrase kLionPhrases[] = {{kLionRoar, 2, 1, 1, 2, .35, 1.0, 1.6, 1.4}, {kLionGrunt, 1, 0, 3, 6, .20, .85, .4, 1.0},
                                   {kLionMoan, 1, 0, 1, 1, .00, .40, 1.2, 1.8}};

constexpr Syllable kTigerRoar[] = {
    {1250, 0,    2,    9,   -5, .32, .07, .35, .3, 1, .2, 1.0, .70, .18,    19,  26, .55, 1, 1, .4, .4}};
constexpr Syllable kTigerSnarl[] = {{650, 160, -4, 3, -5, .35, .06, .35, .5, .9, .4, 1, .85, .35, 30, 34, .5, 0, 1, 0, .4}};
constexpr Syllable kChuff[] = {{480, 260, -18, -18, -20, .40, .10, .45, .0, .15, .0, .8, .20, .90, 21, 19, .95, 0, .8, 0, .4}};
constexpr Phrase kTigerPhrases[] = {{kTigerRoar, 1, 0, 1, 2, .40, 1.0, 1.4, 1.2}, {kTigerSnarl, 1, 0, 1, 3, .55, 1.0, .8, .6},
                                    {kChuff, 1, 0, 1, 2, .00, .42, .4, 1.2}};

constexpr Syllable kTrumpet[] = {
    { 180,  0,   -4,    2,    5, .50, .10, .05, .5, .8, 1, 0.7, .10, .10,    0,   0, 0,  0,  1,  0, .5},
    {1150,  0,    6,    9,    2, .35, .04, .30, 1, 1, .6, 1.0, .30, .12,     0,   0, 0,  0,  1, .25, .4}};
constexpr Syllable kRumble[] = {{3600, 0, -45, -43, -46, .45, .25, .30, .0, .1, .0, 1, .08, .10, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kElephantRoar[] = {{1500, 0, -13, -8, -17, .30, .08, .35, .5, .9, .3, 1, .80, .22, 0, 0, 0, 0, 1, .4, .4}};
constexpr Phrase kElephantPhrases[] = {{kTrumpet, 2, 1, 1, 2, .28, .92, 1.0, 1.6}, {kRumble, 1, 0, 1, 1, .00, .27, 3.0, 1.0},
                                       {kElephantRoar, 1, 0, 1, 1, .75, 1.0, 1.2, 1.0}};

constexpr Syllable kHoo[] = {{270, 170, 0, 3, 0, .40, .18, .35, .0, .1, .0, .8, .03, .12, 0, 0, 0, 0, 1, 0, .45}};
constexpr Syllable kOoAh[] = {
    {165,  55,    0,    2,    0, .40, .15, .35, .0, .05, .0, 0.8, .03, .12,  0,   0, 0,  0,  1,  0, .45},
    {165,  75,    0,    3,    0, .40, .15, .35, .0, .05, .0, 0.8, .03, .12,  0,   0, 0,  0,  1,  0, .45},
    {175,  55,    8,   12,    7, .35, .10, .35, .6, 1, .5, 1.0, .12, .16,    0,   0, 0,  0,  1,  0, .40},
    {190, 230,    9,   13,    6, .35, .10, .40, .6, 1, .5, 1.0, .15, .16,    0,   0, 0,  0,  1,  0, .40}};
constexpr Syllable kScream[] = {{620, 110, 17, 25, 15, .35, .06, .25, .6, 1, .6, 1, .50, .14, 0, 0, 0, 0, 1, .4, .4}};
constexpr Phrase kMonkeyPhrases[] = {{kOoAh, 4, 3, 1, 3, .20, .85, .4, .7}, {kHoo, 1, 0, 2, 5, .00, .45, .4, .9},
                                     {kScream, 1, 0, 2, 4, .74, 1.0, .7, .5}};

constexpr Syllable kGiggle[] = {{115, 72, 2, 9, 0, .35, .10, .45, .3, .8, .2, 1, .12, .16, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kWhoop[] = {{1500, 400, -14, -6, 8, .62, .15, .15, .1, .4, .8, 1, .12, .06, 0, 0, 0, 0, 1, 0, .6}};
constexpr Syllable kCackle[] = {{85, 45, 8, 16, 5, .35, .08, .45, .5, 1, .4, 1, .45, .20, 0, 0, 0, 0, 1, .3, .4}};
constexpr Phrase kHyenaPhrases[] = {{kGiggle, 1, 0, 6, 11, .20, .90, .2, .7}, {kWhoop, 1, 0, 1, 3, .00, .60, .8, 1.4},
                                    {kCackle, 1, 0, 8, 16, .70, 1.0, .1, .5}};

// --- frogs, reptiles, insects ------------------------------------------------
constexpr Syllable kRibbit[] = {
    {125,  38,   -1,    0,    1, .50, .15, .20, .45, .5, .55, 0.8, .04, .06, 0,   0, 0,  0,  1,  0, .5},
    {150,   0,    3,    5,    7, .50, .10, .25, .75, .9, 1, 1.0, .04, .06,   0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kJugORum[] = {{720, 330, -1, 0, -1, .40, .12, .25, .0, .12, .0, 1, .05, .06, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kFrogTrill[] = {{1200, 200, 2, 3, 2, .50, .10, .15, .7, .8, .7, .9, .05, .10, 17, 21, 1, 0, .6, 0, .5}};
constexpr Phrase kFrogPhrases[] = {{kRibbit, 2, 1, 1, 4, .20, 1.0, .3, .45}, {kJugORum, 1, 0, 1, 3, .00, .35, .7, .9},
                                   {kFrogTrill, 1, 0, 1, 1, .55, 1.0, 1.2, .5}};

constexpr Syllable kSnakeHiss[] = {{1500, 200, 0, 0, 0, .50, .12, .40, .4, .8, .4, .9, .00, 1.0, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kRattle[] = {{1800, 150, 0, 0, 0, .50, .15, .25, .9, 1, .9, 1, .00, 1.0, 42, 62, 1, 0, .55, 0, .5}};
constexpr Phrase kSnakePhrases[] = {{kSnakeHiss, 1, 0, 1, 2, .00, .65, 1.5, 1.0}, {kRattle, 1, 0, 1, 1, .45, 1.0, 6.0, .6}};

constexpr Syllable kCricketChirp[] = {{128, 300, 0, .15, -.3, .50, .02, .04, 1, 1, 1, 1, .00, .01, 31.25, 31.25, 1, .3, .72, 0, .5}};
constexpr Syllable kCricketTrill[] = {{2400, 260, 0, .1, -.2, .50, .08, .08, 1, 1, 1, .9, .00, .01, 40, 42, 1, .3, .75, 0, .5}};
constexpr Phrase kCricketPhrases[] = {{kCricketChirp, 1, 0, 3, 9, .00, .92, .2, .30}, {kCricketTrill, 1, 0, 1, 2, .60, 1.0, 9, .3}};

constexpr Syllable kCicada[] = {
    {5200, 300,   0,    0,   -1, .50, .30, .30, .2, .9, .1, 1.0, .10, .88, 165, 185, .9, 0, .8, 0, .5}};
constexpr Syllable kCicadaTicks[] = {
    { 120,  70,   0,    0,    0, .50, .10, .30, .6, .9, .5, 0.8, .10, .88, 170, 170, .9, 0, .8, 0, .5},
    { 260,  70,   0,    0,    0, .50, .10, .30, .7, 1, .6, 1.0, .10, .88,  175, 175, .9, 0, .8, 0, .5}};
constexpr Phrase kCicadaPhrases[] = {{kCicada, 1, 0, 1, 1, .00, 1.0, 9, .5}, {kCicadaTicks, 2, 1, 3, 7, .35, 1.0, .5, .3}};

constexpr Syllable kMosquito[] = {{3600, 250, -2.5, .5, -2, .45, .25, .30, .2, .8, .1, 1, .00, .02, 0, 0, 0, 0, 1, 0, .5}};
constexpr Phrase kMosquitoPhrases[] = {{kMosquito, 1, 0, 1, 1, .00, 1.0, 9, .5}};

constexpr Syllable kBee[] = {{2600, 350, -2, .5, -3, .40, .12, .20, .3, .8, .2, 1, .10, .08, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kBeeLand[] = {{420, 160, -1, 1, -5, .40, .08, .30, .4, .8, .1, .9, .14, .10, 0, 0, 0, 0, 1, 0, .5}};
constexpr Phrase kBeePhrases[] = {{kBee, 1, 0, 1, 1, .00, 1.0, 9, .5}, {kBeeLand, 1, 0, 1, 4, .10, .80, .5, .4}};

// --- sea ---------------------------------------------------------------------
constexpr Syllable kWhaleMoan[] = {{2900, 0, -7, -1, 10, .60, .18, .22, .1, .6, .4, 1, .04, .04, 0, 0, 0, 0, 1, 0, .5}};
constexpr Syllable kWhaleCry[] = {
    { 900, 120,  10,   21,   17, .45, .18, .20, .3, .8, .4, 0.8, .02, .04,   0,   0, 0,  0,  1,  0, .5},
    {1900, 0,    22,   13,   -3, .40, .10, .35, .8, .5, .1, 1.0, .06, .04,   0,   0, 0,  0,  1,  0, .3}};
constexpr Syllable kWhaleGrunt[] = {{420, 230, -13, -9, -15, .40, .12, .40, .0, .3, .0, .9, .38, .10, 0, 0, 0, 0, 1, 0, .45}};
constexpr Syllable kWhaleCreak[] = {{2100, 200, -4, 0, 3, .50, .15, .25, .2, .5, .2, .9, .10, .06, 9, 34, 1, 0, .55, 0, .5}};
constexpr Phrase kWhalePhrases[] = {{kWhaleMoan, 1, 0, 1, 2, .00, .90, 3, 1.4}, {kWhaleCry, 2, 1, 1, 1, .15, 1.0, 1.5, 1.4},
                                    {kWhaleGrunt, 1, 0, 2, 4, .30, 1.0, .5, 1.0}, {kWhaleCreak, 1, 0, 1, 1, .40, 1.0, 1.5, 1.2}};

constexpr Syllable kDolphinWhistle[] = {
    {720, 150,  -11,    5,   -5, .42, .10, .15, .5, .9, .5, 1.0, .00, .02,   0,   0, 0,  0,  1,  0, .5},
    {480,   0,   -7,    3,    9, .55, .10, .15, .5, .9, .6, 0.9, .00, .02,   0,   0, 0,  0,  1,  0, .5}};
constexpr Syllable kDolphinClicks[] = {{1300, 160, 9, 10, 10, .50, .05, .10, 1, 1, 1, .9, .20, .10, 14, 190, 1, 0, .10, .5, .5}};
constexpr Syllable kDolphinSquawk[] = {{360, 90, 2, 5, 0, .40, .08, .25, .7, 1, .6, .9, .20, .06, 260, 330, .9, 2, .5, .4, .5}};
constexpr Phrase kDolphinPhrases[] = {{kDolphinWhistle, 2, 0, 1, 2, .00, .90, .8, .6}, {kDolphinClicks, 1, 0, 1, 2, .20, 1.0, .3, .5},
                                      {kDolphinSquawk, 1, 0, 1, 4, .50, 1.0, .3, .5}};

// --- extinct and imagined ----------------------------------------------------
constexpr Syllable kRexRoar[] = {
    { 750,  0,  -10,   -5,   -1, .60, .25, .04, .0, .2, .5, 0.5, .45, .15,   0,   0, 0,  0,  1, .2, .5},
    {2300, 0,    3,   15,   -7, .32, .05, .42, .7, 1, .15, 1.0, .72, .20,    0,   0, 0,  0,  1, .7, .38}};
constexpr Syllable kRexBoom[] = {{1500, 500, -7, -5, -10, .35, .20, .45, .0, .05, .0, 1, .15, .08, 0, 0, 0, 0, 1, 0, .4}};
constexpr Syllable kRexShriek[] = {{1700, 0, 24, 33, 14, .35, .07, .35, .5, 1, .3, 1, .82, .28, 0, 0, 0, 0, 1, .9, .4}};
constexpr Phrase kRexPhrases[] = {{kRexRoar, 2, 1, 1, 1, .25, 1.0, 2.2, 1.6}, {kRexBoom, 1, 0, 1, 3, .00, .35, 1.2, 1.4},
                                  {kRexShriek, 1, 0, 1, 1, .80, 1.0, 1.4, 1.2}};

constexpr Syllable kDragon[] = {
    { 900, 50,   -8,   -4,   -6, .50, .30, .20, .1, .3, .2, 0.6, .60, .45,   0,   0, 0,  0,  1,  0, .5},
    {1700,  0,    0,    9,   -3, .30, .05, .12, .6, 1, .7, 1.0, .75, .30,    0,   0, 0,  0,  1, .5, .4},
    {2100,  0,  -10,  -12,  -14, .30, .08, .60, .8, 1, .3, 0.9, .60, .95,   23,  13, .45, 0, 1, 0, .3}};
constexpr Syllable kDragonSleep[] = {
    {2200, 350, -12,  -10,  -13, .50, .30, .35, .0, .15, .0, 0.8, .40, .55, 17,  13, .5, 0, 1,  0, .5},
    {1800, 400,  -9,   -9,  -11, .50, .35, .35, .2, .3, .2, 0.6, .30, .93,   0,   0, 0,  0,  1,  0, .5}};
constexpr Phrase kDragonPhrases[] = {{kDragon, 3, 1, 1, 1, .25, 1.0, 1.8, 1.4}, {kDragonSleep, 2, 0, 1, 2, .00, .28, 1.5, .8}};

constexpr Syllable kAlienTalk[] = {
    {150,  35,    0,   13,    4, .40, .12, .25, .1, 1, .3, 0.9, .05, .05,   24,  40, .3, 4, 1, .8, .5},
    {260,  45,   14,   -5,    9, .50, .10, .25, .9, .1, .8, 1.0, .10, .05,  34,  30, .6, 2, 1, .8, .5},
    { 90,  25,   -8,   10,   -3, .50, .10, .30, .2, .9, .2, 0.8, .05, .05,   0,   0, 0,  0,  1, .4, .5}};
constexpr Syllable kAlienSing[] = {{1400, 120, -5, 3, 0, .40, .20, .25, .0, .7, .2, 1, .02, .05, 0, 0, 0, 0, 1, .9, .5}};
constexpr Syllable kAlienZap[] = {{520, 60, 26, 4, -14, .35, .03, .30, 1, .5, .0, 1, .30, .06, 55, 14, .7, 3, 1, 1, .5}};
constexpr Phrase kAlienPhrases[] = {{kAlienTalk, 3, 1, 1, 4, .10, .90, .5, .6}, {kAlienSing, 1, 0, 1, 2, .00, .60, 2, .8},
                                    {kAlienZap, 1, 0, 1, 4, .60, 1.0, .3, .5}};

#define ZERO_PHRASES(p) p, static_cast<std::uint8_t>(sizeof(p) / sizeof(p[0]))
#define ZERO_TUNED_TRACT(f) {f, 2.0f * f, 3.0f * f, 4.1f * f}, {f, 2.0f * f, 3.0f * f, 4.1f * f}

constexpr Species kBestiary[] = {
    {"SONGBIRD", 100, Organ::Syrinx, .10f, 9000, 0, ZERO_TUNED_TRACT(2637), {.5, .1, .02, 0}, {1, .3, .1, 0}, {2, 3, 3, 3},
     .35f, 1, 5.3f, 6, 0, 3, 2.5f, false, 0, ZERO_PHRASES(kBirdPhrases)},
    {"CUCKOO", 76, Organ::Syrinx, .12f, 5000, 0, ZERO_TUNED_TRACT(659), {.8, .1, .02, 0}, {1, .3, .1, 0}, {2, 3, 3, 3},
     .4f, 1, 4, 5, 0, 1, .4f, false, 0, ZERO_PHRASES(kCuckooPhrases)},
    {"OWL", 67, Organ::Syrinx, .08f, 2500, 0, ZERO_TUNED_TRACT(392), {.8, .1, .02, 0}, {1, .3, .15, .1}, {2, 3, 3, 3},
     .4f, 1, 7.3f, 5.5f, .18f, 2, .6f, false, 0, ZERO_PHRASES(kOwlPhrases)},
    {"CROW", 66, Organ::Folds, .42f, 9000, .02f, {700, 1300, 2400, 3800}, {1150, 1750, 2900, 4300}, {1, .7, .3, .1},
     {.8, 1, .6, .35}, {4, 5, 6, 6}, .05f, 0, 3.6f, 6, 0, 3, 1, false, 0, ZERO_PHRASES(kCrowPhrases)},
    {"GULL", 77, Organ::Folds, .50f, 9000, .006f, {900, 1900, 3300, 5000}, {1450, 2800, 4300, 6200}, {1, .5, .2, .1},
     {1, .9, .6, .3}, {4, 5, 6, 6}, .10f, .3f, 5.1f, 6, 0, 3, .8f, false, 0, ZERO_PHRASES(kGullPhrases)},
    {"ROOSTER", 71, Organ::Folds, .48f, 8000, .008f, {600, 1400, 2700, 4200}, {1050, 2100, 3400, 5000}, {1, .5, .2, .1},
     {1, .9, .7, .35}, {4, 5, 6, 6}, .08f, .2f, 7.2f, 6, .1f, 2, .8f, false, 0, ZERO_PHRASES(kRoosterPhrases)},
    {"DUCK", 57, Organ::Folds, .32f, 10000, .010f, {700, 1450, 2600, 3900}, {1150, 2250, 3300, 4500}, {.8, .6, .3, .1},
     {.8, 1, .8, .4}, {7, 9, 9, 8}, .02f, 0, 3, 6, 0, 3, .8f, false, 0, ZERO_PHRASES(kDuckPhrases)},
    {"CAT", 72, Organ::Folds, .55f, 7000, .004f, {520, 1700, 3600, 6200}, {1300, 2600, 4600, 7600}, {1, .30, .10, .04},
     {1, .75, .45, .25}, {5, 7, 8, 8}, .02f, 0, 6.4f, 6, .12f, 3, .9f, false, 0, ZERO_PHRASES(kCatPhrases)},
    {"DOG", 65, Organ::Folds, .50f, 7000, .015f, {380, 950, 2300, 3800}, {850, 1550, 2700, 4200}, {1, .40, .12, .05},
     {1, .8, .4, .2}, {4, 5, 7, 7}, .03f, 0, 4.7f, 6, 0, 4, 1, false, 0, ZERO_PHRASES(kDogPhrases)},
    {"WOLF", 62, Organ::Folds, .80f, 2600, .003f, {380, 780, 2300, 3600}, {640, 1150, 2600, 3900}, {1, .30, .05, .02},
     {1, .5, .18, .08}, {3, 5, 7, 7}, .12f, 0, 5.2f, 4.6f, .16f, 3, 1.5f, false, 0, ZERO_PHRASES(kWolfPhrases)},
    {"COW", 47, Organ::Folds, .55f, 4500, .006f, {220, 720, 1800, 2900}, {520, 950, 2200, 3200}, {1, .25, .05, .02},
     {1, .7, .30, .15}, {4, 6, 7, 7}, .02f, 0, 9.4f, 5, .06f, 3, .8f, false, 0, ZERO_PHRASES(kCowPhrases)},
    {"SHEEP", 55, Organ::Folds, .45f, 7000, .012f, {380, 1200, 2500, 3600}, {780, 1650, 2750, 3900}, {1, .40, .15, .06},
     {1, .9, .6, .30}, {5, 7, 8, 8}, .02f, 0, 4, 6, 0, 3, 1.2f, false, 0, ZERO_PHRASES(kSheepPhrases)},
    {"GOAT", 60, Organ::Folds, .45f, 8000, .012f, {450, 1400, 2800, 4000}, {900, 1900, 3050, 4400}, {1, .40, .15, .06},
     {1, 1, .7, .35}, {5, 7, 8, 8}, .02f, 0, 6.2f, 6, 0, 3, 1.2f, false, 0, ZERO_PHRASES(kGoatPhrases)},
    {"PIG", 45, Organ::Folds, .45f, 6000, .030f, {330, 900, 2200, 3500}, {650, 1250, 2600, 4000}, {1, .60, .25, .10},
     {1, .9, .5, .25}, {4, 5, 6, 6}, .03f, 0, 5.3f, 6, 0, 3, 1.2f, false, 1, ZERO_PHRASES(kPigPhrases)},
    {"HORSE", 71, Organ::Folds, .52f, 7000, .008f, {360, 900, 2200, 3500}, {720, 1500, 2900, 4400}, {1, .45, .15, .06},
     {1, .9, .5, .25}, {4, 5, 7, 7}, .03f, 0, 17.4f, 6, 0, 2, .8f, false, 0, ZERO_PHRASES(kHorsePhrases)},
    {"DONKEY", 55, Organ::Folds, .42f, 7000, .012f, {330, 850, 2200, 3400}, {680, 1300, 2600, 3900}, {1, .5, .2, .1},
     {1, .9, .6, .3}, {4, 6, 7, 7}, .03f, 0, 6.6f, 6, 0, 2, .8f, false, 0, ZERO_PHRASES(kDonkeyPhrases)},
    {"LION", 48, Organ::Folds, .50f, 3500, .020f, {180, 520, 1300, 2300}, {390, 850, 1700, 2800}, {1, .45, .12, .05},
     {1, .85, .4, .2}, {3, 4, 5, 5}, .05f, 0, 5.4f, 6, 0, 2, .8f, false, 0, ZERO_PHRASES(kLionPhrases)},
    {"TIGER", 46, Organ::Folds, .45f, 5000, .025f, {200, 580, 1500, 2600}, {470, 1000, 2050, 3300}, {1, .5, .2, .1},
     {1, .95, .6, .35}, {3, 4, 5, 5}, .05f, 0, 6.8f, 6, 0, 3, .8f, false, 0, ZERO_PHRASES(kTigerPhrases)},
    {"ELEPHANT", 64, Organ::Folds, .42f, 9000, .010f, {150, 420, 1100, 2300}, {820, 1650, 2900, 4300}, {1, .40, .12, .05},
     {.9, 1, .9, .6}, {3, 5, 6, 6}, .10f, 0, 6.3f, 6, .05f, 2, .8f, false, 0, ZERO_PHRASES(kElephantPhrases)},
    {"MONKEY", 62, Organ::Folds, .60f, 6000, .006f, {370, 760, 2300, 3600}, {980, 1520, 2800, 4200}, {1, .35, .06, .03},
     {1, .85, .45, .25}, {4, 6, 7, 7}, .04f, 0, 5.8f, 6, 0, 3, 1, false, 0, ZERO_PHRASES(kMonkeyPhrases)},
    {"HYENA", 73, Organ::Folds, .55f, 7000, .008f, {450, 1000, 2400, 3800}, {920, 1750, 3000, 4500}, {1, .40, .12, .05},
     {1, .8, .45, .2}, {4, 6, 7, 7}, .05f, 0, 5.1f, 6, 0, 3, 1.5f, false, 0, ZERO_PHRASES(kHyenaPhrases)},
    {"FROG", 43, Organ::Folds, .30f, 9000, .010f, {260, 1050, 2200, 3300}, {900, 2350, 3300, 4300}, {1, .5, .12, .04},
     {.7, 1, .5, .2}, {8, 9, 8, 8}, .0f, 0, 5, 6, 0, 2, .8f, false, 0, ZERO_PHRASES(kFrogPhrases)},
    {"SNAKE", 60, Organ::Folds, .50f, 12000, .02f, {2400, 4800, 7200, 9500}, {3400, 6200, 8800, 11500}, {.7, 1, .7, .4},
     {.5, 1, 1, .8}, {1.5f, 2, 2, 2}, .10f, 0, 5, 6, 0, 0, 0, true, 0, ZERO_PHRASES(kSnakePhrases)},
    {"CRICKET", 110, Organ::Syrinx, .06f, 9000, 0, ZERO_TUNED_TRACT(4699), {1, .2, 0, 0}, {1, .2, 0, 0}, {4, 4, 4, 4},
     .15f, 1, .4f, 6, 0, 0, .25f, true, 0, ZERO_PHRASES(kCricketPhrases)},
    {"CICADA", 88, Organ::Folds, .30f, 12000, .02f, {3800, 5000, 6600, 8600}, {4300, 5700, 7400, 9500}, {.8, .8, .5, .3},
     {.9, 1, .8, .5}, {5, 6, 6, 5}, .0f, 0, 5, 6, 0, 0, .3f, true, 0, ZERO_PHRASES(kCicadaPhrases)},
    {"MOSQUITO", 71, Organ::Folds, .60f, 9000, .004f, {900, 2300, 4500, 7000}, {1000, 2900, 5200, 7800}, {1, .5, .15, .05},
     {.9, 1, .6, .3}, {3, 4, 4, 4}, .15f, 0, .35f, .7f, .35f, 1, .8f, true, 0, ZERO_PHRASES(kMosquitoPhrases)},
    {"BEE", 57, Organ::Folds, .45f, 6000, .020f, {420, 1100, 2500, 4200}, {520, 1400, 2900, 4600}, {1, .6, .2, .08},
     {1, .9, .5, .25}, {3, 4, 4, 4}, .10f, 0, .3f, 1.1f, .45f, 2, .8f, true, 0, ZERO_PHRASES(kBeePhrases)},
    {"WHALE", 55, Organ::Folds, .82f, 2400, .003f, {200, 620, 1500, 2600}, {470, 1150, 2200, 3400}, {1, .30, .08, .03},
     {1, .6, .25, .10}, {3, 5, 6, 6}, .12f, 0, 7.4f, 3.5f, .20f, 2, 2, false, 0, ZERO_PHRASES(kWhalePhrases)},
    {"DOLPHIN", 112, Organ::Syrinx, .06f, 12000, 0, ZERO_TUNED_TRACT(5274), {.6, .1, 0, 0}, {1, .2, 0, 0}, {2, 3, 3, 3},
     .4f, 1, 6.3f, 6, 0, 2, 1.5f, false, 0, ZERO_PHRASES(kDolphinPhrases)},
    {"DINOSAUR", 33, Organ::Folds, .48f, 4000, .025f, {110, 330, 950, 1900}, {340, 800, 1650, 2800}, {1, .45, .10, .04},
     {1, 1, .6, .35}, {3, 4, 5, 5}, .05f, 0, 30.3f, 5, 0, 2, 1, false, 0, ZERO_PHRASES(kRexPhrases)},
    {"DRAGON", 36, Organ::Folds, .42f, 5000, .030f, {120, 380, 1050, 2300}, {310, 760, 1750, 3700}, {1, .5, .15, .06},
     {1, 1, .7, .5}, {3, 4, 5, 4}, .06f, 0, 18.6f, 5, 0, 2, 1, false, 0, ZERO_PHRASES(kDragonPhrases)},
    {"ALIEN", 62, Organ::Folds, .60f, 8000, .002f, {300, 850, 2300, 3500}, {900, 2400, 3300, 5200}, {1, .6, .3, .1},
     {1, 1, .6, .3}, {8, 11, 10, 9}, .02f, 0, 6.7f, 7, .5f, 5, 4, false, 1, ZERO_PHRASES(kAlienPhrases)},
};
#undef ZERO_TUNED_TRACT
#undef ZERO_PHRASES

constexpr unsigned kSpeciesCount = sizeof(kBestiary) / sizeof(kBestiary[0]);

enum SpeciesId : unsigned {
    Songbird, Cuckoo, Owl, Crow, Gull, Rooster, Duck, Cat, Dog, Wolf, Cow, Sheep, Goat, Pig, Horse, Donkey,
    Lion, Tiger, Elephant, Monkey, Hyena, Frog, Snake, Cricket, Cicada, Mosquito, Bee, Whale, Dolphin, Dinosaur, Dragon, Alien
};

} // namespace zero::critter
