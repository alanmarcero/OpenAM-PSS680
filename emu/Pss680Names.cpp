#include "emu/Pss680Names.h"
#include <cstddef>

namespace pss680 {

namespace {

// Verbatim 1988 Yamaha PortaSound PSS-680 Operating Manual p. 40 voice list (00-99).
constexpr std::array<const char*, 100> kVoiceNames = {
    "Synth Brass",        "Jazz Organ",          "Pipe Organ 1",        "Piano 1",             "Harpsichord 1",
    "Electric Piano 1",   "Celesta",             "Vibraphone",          "Marimba 1",           "Steel Drum 1",
    "Violin 1",           "Cello",               "Jazz Guitar",         "Rock Guitar 1",       "Wood Bass 1",
    "Trumpet",            "Trombone",            "Horn",                "Soprano Sax",         "Clarinet",
    "Flute",              "Oboe",                "Harmonica",           "Whistle",             "Music Box",
    "Honky-Tonk Piano",   "Toy Piano",           "Transistor Organ",    "Tremolo Organ",       "Small Church Organ",
    "Funky Clavi",        "Accordion",           "Glockenspiel",        "Hawaiian Guitar",     "Banjo",
    "Bowed Bass",         "Acoustic Guitar",     "Harp",                "Picked Bass",         "Slap Bass",
    "Ukulele",            "Strings",             "Alpenhorn",           "Bagpipe",             "Mute Trumpet",
    "Tenor Sax",          "Jug",                 "Panflute",            "Ice Block",           "Reed Organ",
    "Electronic Organ",   "Pipe Organ 2",        "Piano 2",             "Harpsichord 2",       "Electric Piano 2",
    "Glass Celesta",      "Bandoneon",           "Street Organ",        "Synth Bass",          "Marimba 2",
    "Steel Drum 2",       "Chimes",              "Tubular Bells",       "Hand Bell",           "Carillon",
    "Synth Tom",          "Timpani",             "Violin 2",            "Rock Guitar 2",       "Tremolo Guitar",
    "Rock Guitar 3",      "Pedal Steel Guitar",  "12String Guitar",     "Classic Guitar",      "Mandolin",
    "Sitar",              "Koto",                "Shamisen",            "Jamisen",             "Mute Bass",
    "Electric Bass",      "Wood Bass 2",         "Electric Trumpet",    "Wow Trumpet",         "Tuba",
    "Alto Sax",           "Bass Clarinet",       "Bassoon",             "Recorder",            "Ocarina",
    "Piccolo",            "Samba Whistle",       "Brass Ensemble",      "Woodwind Ensemble",   "Human Voice 1",
    "Human Voice 2",      "Human Chorus",        "Kazoo",               "Musical Saw",         "Sine Wave",
};

// Native categories mapped cleanly to suite::standardCategories() by PatchBankManager.
constexpr std::array<const char*, 100> kVoiceCategories = {
    "Brass",      "Organ",      "Organ",      "Keys",       "Keys",
    "Keys",       "Mallet",     "Mallet",     "Mallet",     "Mallet",
    "Strings",    "Strings",    "Guitar",     "Guitar",     "Bass",
    "Brass",      "Brass",      "Brass",      "Woodwind",   "Woodwind",
    "Woodwind",   "Woodwind",   "Woodwind",   "Woodwind",   "Mallet",
    "Keys",       "Keys",       "Organ",      "Organ",      "Organ",
    "Keys",       "Organ",      "Mallet",     "Guitar",     "Guitar",
    "Bass",       "Guitar",     "Pluck",      "Bass",       "Bass",
    "Guitar",     "Strings",    "Brass",      "Woodwind",   "Brass",
    "Woodwind",   "FX",         "Woodwind",   "FX",         "Organ",
    "Organ",      "Organ",      "Keys",       "Keys",       "Keys",
    "Mallet",     "Organ",      "Organ",      "Bass",       "Mallet",
    "Mallet",     "Mallet",     "Mallet",     "Mallet",     "Mallet",
    "Percussion", "Percussion", "Strings",    "Guitar",     "Guitar",
    "Guitar",     "Guitar",     "Guitar",     "Guitar",     "Guitar",
    "Guitar",     "Guitar",     "Guitar",     "Guitar",     "Bass",
    "Bass",       "Bass",       "Brass",      "Brass",      "Brass",
    "Woodwind",   "Woodwind",   "Woodwind",   "Woodwind",   "Woodwind",
    "Woodwind",   "Woodwind",   "Brass",      "Woodwind",   "Choir",
    "Choir",      "Choir",      "FX",         "Lead",       "Lead",
};

// Verbatim 1988 Yamaha PortaSound PSS-680 Operating Manual p. 40 style list (00-99).
constexpr std::array<const char*, 100> kStyleNames = {
    "Rhythm & Blues 1",      "Rhythm & Blues 2",      "Slow Blues",            "Gospel",                "Disco",
    "Rap",                   "Safari",                "Fusion 1",              "Fusion 2",              "16Beat 1",
    "16Beat 2",              "Techno Rock 1",         "Techno Rock 2",         "Funk 1",                "Funk 2",
    "Funk 3",                "Funk 4",                "Rock'n' Roll 1",        "Rock'n' Roll 2",        "Rock'n' Roll 3",
    "Rock-a-Ballad",         "Hard Rock",             "Heavy Metal",           "Speed Metal",           "Pop Rock 1",
    "Pop Rock 2",            "Rock Baroque",          "Christmas Rock",        "Oriental Rock",         "Brass Rock",
    "Swing Guitar",          "Swing Piano",           "Swing Organ",           "Swing Vibraphone",      "Big Band 1",
    "Big Band 2",            "Big Band 3",            "Big Band (Waltz)",      "Modern Jazz",           "Jazz Waltz",
    "5/4 Swing",             "Jazz Ballad",           "Shuffle",               "Boogie Woogie Piano 1", "Boogie Woogie Piano 2",
    "Boogie Woogie Piano 3", "Boogie Big Band 1",     "Boogie Big Band 2",     "Dixieland Combo",       "Dixieland Banjo",
    "Jazz Baroque",          "Bossa Nova 1",          "Bossa Nova 2",          "Samba 1",               "Samba 2",
    "Samba 3",               "Salsa 1",               "Salsa 2",               "Salsa 3",               "Tango",
    "Habanera",              "Mambo 1",               "Mambo 2",               "Mambo 3",               "Rhumba",
    "Cha-Cha-Cha",           "Conga",                 "Merengue",              "Calypso 1",             "Calypso 2",
    "Son Afro",              "Reggae",                "Cuban",                 "Beguine",               "Island Folklore",
    "Mariachi",              "Argentine Folklore",    "March 1",               "March 2",               "Majestic March",
    "Fanfare",               "Lullaby",               "Baroque",               "Baroque (Waltz)",       "String Quartet",
    "Viennese Waltz",        "Polka",                 "Bolero",                "Flamenco",              "Classical Guitar",
    "Ragtime Piano",         "Country",               "Country Piano",         "Country Steel Guitar",  "Bluegrass",
    "Street Organ",          "Hawaiian",              "Mandolin Band",         "Chanson",               "Barbershop Quartet",
};

// Verbatim 1988 Yamaha PortaSound PSS-680 Operating Manual p. 15 percussion sets A-D.
constexpr std::array<std::array<const char*, 8>, 4> kDrumPadNames = {{
    { "Rim shot",   "Snare low",  "Tom low",        "Tom mid",        "Tom hi",        "Brush",         "Brush hit",    "Ride cymbal" },
    { "Bass drum",  "Snare hi",   "Synth tom low",  "Synth tom mid",  "Synth tom hi",  "Hi-hat closed", "Hi-hat open",  "Crash cymbal" },
    { "Bongo low",  "Bongo hi",   "Agogo low",      "Agogo hi",       "Cuica low",     "Cuica hi",      "Tambourine",   "Splash cymbal" },
    { "Conga low",  "Conga hi",   "Timbale low",    "Timbale hi",     "Cowbell",       "Cabasa",        "Hand clap",    "Whistle" },
}};

constexpr std::array<std::array<const char*, 8>, 4> kDrumPadShortNames = {{
    { "RIM",   "SNR L", "TOM L", "TOM M", "TOM H", "BRUSH", "B HIT", "RIDE" },
    { "BASS",  "SNR H", "STOML", "STOMM", "STOMH", "HH CL", "HH OP", "CRASH" },
    { "BNG L", "BNG H", "AGO L", "AGO H", "CUI L", "CUI H", "TAMB",  "SPLSH" },
    { "CNG L", "CNG H", "TIM L", "TIM H", "COWBL", "CABAS", "CLAP",  "WHIST" },
}};

constexpr std::array<const char*, 6> kEffectNames = {
    "VIBRATO", "SUSTAIN", "REVERB", "PORTAMENTO", "STEREO CHORUS", "DUET"
};

constexpr std::array<const char*, 9> kSynthParamNames = {
    "ATTACK RATE [0] (OP1)",
    "ATTACK RATE [1] (OP2)",
    "DECAY RATE [2] (OP1)",
    "DECAY RATE [3] (OP2)",
    "FREQUENCY [4] (OP1)",
    "FREQUENCY [5] (OP2)",
    "FEED BACK LEVEL [6]",
    "MODULATION LEVEL [7]",
    "TOTAL LEVEL [8]",
};

constexpr std::array<const char*, 7> kFuncParamNames = {
    "TEMPO (10-220)",
    "MELODY VOL. [b] (1-9)",
    "TRANSPOSE [9] (-12..+12)",
    "TUNING [a] (-16..+16)",
    "MIDI MODE [c] (00/99)",
    "RECEIVE CH. FILTER [d]",
    "TRANSMIT CH. / BULK DUMP [E]",
};

constexpr std::array<const char*, 4> kSinTblNames = {
    "SINE", "SIN^2", "HALF SIN", "HALF SIN^2"
};

} // namespace

const char* voiceName(int index0to99) {
    if (index0to99 >= 0 && index0to99 < 100)
        return kVoiceNames[static_cast<size_t>(index0to99)];
    if (index0to99 >= 250 && index0to99 <= 254) {
        static constexpr const char* kCustom[5] = {
            "Bank 1", "Bank 2", "Bank 3", "Bank 4", "Bank 5"
        };
        return kCustom[index0to99 - 250];
    }
    return "Custom Edit";
}

const char* voiceCategory(int idx) {
    if (idx < 0 || idx >= 100)
        return "User";
    return kVoiceCategories[static_cast<size_t>(idx)];
}

const char* styleName(int index0to99) {
    if (index0to99 >= 0 && index0to99 < 100)
        return kStyleNames[static_cast<size_t>(index0to99)];
    return "Custom";
}

const char* drumPadName(int set0to3, int pad0to7) {
    if (set0to3 < 0 || set0to3 > 3 || pad0to7 < 0 || pad0to7 > 7)
        return "Pad";
    return kDrumPadNames[static_cast<size_t>(set0to3)][static_cast<size_t>(pad0to7)];
}

const char* drumPadShortName(int set0to3, int pad0to7) {
    if (set0to3 < 0 || set0to3 > 3 || pad0to7 < 0 || pad0to7 > 7)
        return "PAD";
    return kDrumPadShortNames[static_cast<size_t>(set0to3)][static_cast<size_t>(pad0to7)];
}

const char* effectName(int effect0to5) {
    if (effect0to5 < 0 || effect0to5 > 5)
        return "FX";
    return kEffectNames[static_cast<size_t>(effect0to5)];
}

const char* synthParamName(int param0to8) {
    if (param0to8 < 0 || param0to8 > 8)
        return "TEMPO";
    return kSynthParamNames[static_cast<size_t>(param0to8)];
}

const char* funcParamName(int func0to6) {
    if (func0to6 < 0 || func0to6 > 6)
        return "TEMPO";
    return kFuncParamNames[static_cast<size_t>(func0to6)];
}

const char* sinTblName(int tbl0to3) {
    return kSinTblNames[static_cast<size_t>(tbl0to3 & 3)];
}

} // namespace pss680
