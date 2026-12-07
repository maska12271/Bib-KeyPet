/* Bib's moods. Plain C so the pet logic can pick them without LVGL. */
#pragma once

enum {
    /* the first twelve have debug keys 1..9 0 - = */
    BIB_NEUTRAL, BIB_HAPPY, BIB_SAD, BIB_ANGRY, BIB_SURPRISED, BIB_SLEEPY, BIB_ASLEEP, BIB_SKEPTICAL,
    BIB_CURIOUS, BIB_LOVE, BIB_DIZZY, BIB_OUCH,
    /* body */
    BIB_STONED, BIB_PINKEYE, BIB_NAUSEOUS, BIB_SICK, BIB_TIRED, BIB_EXHAUSTED,
    /* anger, from mild to red */
    BIB_ANNOYED, BIB_FURIOUS, BIB_RAGE, BIB_SWEARING, BIB_INDIGNANT, BIB_BELLIGERENT, BIB_HURT,
    /* dark side */
    BIB_SUSPICIOUS, BIB_CYNICAL, BIB_AFRAID, BIB_NERVOUS, BIB_DESPONDENT, BIB_LONELY, BIB_GLOOMY, BIB_DULL,
    BIB_SHY, BIB_SMUG, BIB_BORED, BIB_SHOCKED, BIB_DISMAYED, BIB_PUZZLED,
    /* bright side */
    BIB_AMAZED, BIB_CHEEKY, BIB_CONTENT, BIB_COMFY,
    /* answers: a nod, a head shake */
    BIB_YES, BIB_NO,
    BIB_REFUSE, /* full: turns his face away from the food */
    BIB_HUNGRY, /* wants food: big pleading eyes up, drooling (before he gets hangry) */
    BIB_GROGGY, /* overslept: lids heavy and uneven, slow, cross with the morning */
    BIB_MOOD_COUNT
};
