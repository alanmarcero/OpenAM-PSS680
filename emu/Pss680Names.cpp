#include "emu/Pss680Names.h"

namespace pss680 {

namespace {

// Authentic 1988 Yamaha PortaSound PSS-680 100-Voice Factory Preset List (00-99)
constexpr std::array<const char*, 100> kVoiceNames = {
    "Synth Brass",       "Jazz Organ",        "Pipe Organ 1",      "Piano 1",           "Harpsichord 1",
    "Electric Piano 1",  "Celesta",           "Vibraphone",        "Marimba 1",         "Steel Drum 1",
    "Violin",            "Cello",             "Jazz Guitar",       "Rock Guitar 1",     "Wood Bass 1",
    "Trumpet",           "Trombone",          "Horn",              "Soprano Sax",       "Clarinet",
    "Flute",             "Oboe",              "Harmonica",         "Whistle",           "Music Box",
    "Piano 2",           "Electric Piano 2",  "Honky-Tonk Piano",  "Harpsichord 2",     "Clavichord",
    "Pipe Organ 2",      "Reed Organ",        "Electronic Organ",  "Accordion",         "Chime",
    "Bell",              "Glockenspiel",      "Xylophone",         "Marimba 2",         "Kalimba",
    "Steel Drum 2",      "Timpani",           "Strings 1",         "Strings 2",         "Pizzicato",
    "Harp",              "Banjo",             "Mandolin",          "Acoustic Guitar",   "Folk Guitar",
    "Rock Guitar 2",     "Hawaiian Guitar",   "Electric Bass 1",   "Electric Bass 2",   "Wood Bass 2",
    "Synth Bass 1",      "Synth Bass 2",      "Slap Bass",         "Tuba",              "Brass Ensemble",
    "Muted Trumpet",     "Alto Sax",          "Tenor Sax",         "Bassoon",           "Piccolo",
    "Pan Flute",         "Recorder",          "Bagpipe",           "Ocarina",           "Shamisen",
    "Koto",              "Sitar",             "Synth Lead 1",      "Synth Lead 2",      "Synth Lead 3",
    "Synth Pad 1",       "Synth Pad 2",       "Synth Strings",     "Synth Clavi",       "Synth Bell",
    "Synth Piano",       "Synth Guitar",      "Cosmic",            "Space Chime",       "Laser",
    "Starlight",         "Ice Block",         "Crystal",           "Water Drop",        "Wind Chime",
    "Fantasy 1",         "Fantasy 2",         "Percussion Synth",  "Metallic",          "Human Voice 1",
    "Human Voice 2",     "Human Chorus",      "Kazoo",             "Musical Saw",       "Sine Wave",
};

constexpr std::array<const char*, 100> kStyleNames = {
    "Rhythm & Blues 1",  "Rhythm & Blues 2",  "Slow Blues",        "Gospel",            "Disco",
    "Rap",               "Safari",            "Fusion 1",          "Fusion 2",          "16 Beat 1",
    "16 Beat 2",         "Techno Rock 1",     "Techno Rock 2",     "Funk 1",            "Funk 2",
    "Funk 3",            "Funk 4",            "Rock 'n Roll 1",    "Rock 'n Roll 2",    "Rock 'n Roll 3",
    "Rock-a-Ballad",     "Hard Rock",         "Heavy Metal",       "8 Beat 1",          "8 Beat 2",
    "8 Beat 3",          "8 Beat 4",          "Pops 1",            "Pops 2",            "Pops 3",
    "Swing Guitar",      "Big Band 1",        "Big Band 2",        "Jazz Waltz",        "Swing 1",
    "Swing 2",           "Dixieland",         "Ragtime",           "Slow Jazz",         "Jazz Ballad",
    "Modern Jazz",       "Bebop",             "Jazz Rock",         "Shuffle 1",         "Shuffle 2",
    "Slow Rock 1",       "Slow Rock 2",       "6/8 Ballad",        "12/8 Blues",        "Soul",
    "Boogie Woogie 1",   "Boogie Woogie 2",   "Twist",             "Surf Rock",         "Reggae 1",
    "Reggae 2",          "Ska",               "Calypso",           "Bossa Nova 1",      "Bossa Nova 2",
    "Latin Pop",         "Samba 1",           "Samba 2",           "Mambo",             "Rhumba",
    "Cha-Cha",           "Beguine",           "Tango 1",           "Tango 2",           "Salsa",
    "Country 1",         "Country 2",         "Bluegrass",         "Country Waltz",     "Western",
    "Folk",              "Polka 1",           "Polka 2",           "Waltz 1",           "Waltz 2",
    "March 1",           "March 2",           "6/8 March",         "Viennese Waltz",    "Minuet",
    "Baroque",           "Habanera",          "Bolero",            "Pasodoble",         "Flamenco",
    "Lullaby",           "Chorale",           "Ballad 1",          "Ballad 2",          "New Age",
    "Synth Pop 1",       "Synth Pop 2",       "Electro",           "Eurobeat",          "Fanfare",
};

constexpr std::array<std::array<const char*, 8>, 4> kDrumPadNames = {{
    // SET A (Acoustic / Standard)
    { "RIM SHOT", "SNARE LO", "TOM LO", "TOM MID", "TOM HI", "BRUSH", "BRUSH HIT", "RIDE CYM" },
    // SET B (Rock / Electronic)
    { "BASS DRUM", "SNARE HI", "SYN TOM L", "SYN TOM M", "SYN TOM H", "HI-HAT CL", "HI-HAT OP", "CRASH CYM" },
    // SET C (Latin 1)
    { "BONGO LO", "BONGO HI", "AGOGO LO", "AGOGO HI", "CUICA LO", "CUICA HI", "TAMBOURINE", "SPLASH CYM" },
    // SET D (Latin 2 / FX)
    { "CONGA LO", "CONGA HI", "TIMBALE L", "TIMBALE H", "COWBELL", "CABASA", "HAND CLAP", "WHISTLE" },
}};

constexpr std::array<const char*, 6> kEffectNames = {
    "VIBRATO", "SUSTAIN", "REVERB", "PORTAMENTO", "STEREO CHORUS", "DUET"
};

constexpr std::array<const char*, 9> kSynthParamNames = {
    "SPECTRUM (OP1 AR)",
    "ATTACK (OP2 AR)",
    "MOD DECAY (OP1 D2R)",
    "CAR DECAY (OP2 D2R)",
    "MOD RATIO (OP1 MUL)",
    "CAR RATIO (OP2 MUL)",
    "FEEDBACK (FB)",
    "MOD LEVEL (OP1 TL)",
    "TOTAL LEVEL (OP2 TL)",
};

constexpr std::array<const char*, 4> kSinTblNames = {
    "SINE", "SIN^2", "HALF SIN", "HALF SIN^2"
};

} // namespace

const char* voiceName(int index0to99) {
    if (index0to99 >= 0 && index0to99 < 100) return kVoiceNames[index0to99];
    if (index0to99 >= 250 && index0to99 <= 254) {
        static const char* kCustom[5] = {
            "Custom Bank 1", "Custom Bank 2", "Custom Bank 3", "Custom Bank 4", "Custom Bank 5"
        };
        return kCustom[index0to99 - 250];
    }
    return "Custom Edit";
}

const char* voiceCategory(int idx) {
    if (idx < 0 || idx >= 100) return "USER";
    if (idx == 0 || idx == 59 || (idx >= 15 && idx <= 17) || idx == 60) return "BRASS";
    if (idx == 1 || idx == 2 || (idx >= 30 && idx <= 33)) return "ORGAN";
    if (idx == 3 || idx == 4 || idx == 5 || (idx >= 25 && idx <= 29)) return "KEYS";
    if ((idx >= 6 && idx <= 9) || (idx >= 34 && idx <= 41)) return "MALLET";
    if (idx == 10 || idx == 11 || (idx >= 42 && idx <= 45)) return "STRINGS";
    if (idx == 12 || idx == 13 || (idx >= 46 && idx <= 51) || (idx >= 69 && idx <= 71)) return "GUITAR";
    if (idx == 14 || (idx >= 52 && idx <= 58)) return "BASS";
    if ((idx >= 18 && idx <= 24) || (idx >= 61 && idx <= 68)) return "WINDS";
    if (idx >= 72 && idx <= 81) return "SYNTH";
    return "FX/VOX";
}

const char* styleName(int index0to99) {
    if (index0to99 >= 0 && index0to99 < 100) return kStyleNames[index0to99];
    return "Custom";
}

const char* drumPadName(int set0to3, int pad0to7) {
    if (set0to3 < 0 || set0to3 > 3 || pad0to7 < 0 || pad0to7 > 7) return "PAD";
    return kDrumPadNames[set0to3][pad0to7];
}

const char* effectName(int effect0to5) {
    if (effect0to5 < 0 || effect0to5 > 5) return "FX";
    return kEffectNames[effect0to5];
}

const char* synthParamName(int param0to8) {
    if (param0to8 < 0 || param0to8 > 8) return "TEMPO";
    return kSynthParamNames[param0to8];
}

const char* sinTblName(int tbl0to3) {
    return kSinTblNames[tbl0to3 & 3];
}

} // namespace pss680
