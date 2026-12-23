/* sdr_band.c - the receiver's bands (sdr_app.h, docs/SDR.md): where they are,
 * how their stations are spaced and sent. Region 1 (Europe, Africa, the
 * Middle East). */
#include "sdr_app.h"

static const sb_band_t SCOPE[SB_N] = {
    [SB_FREE] = { "Free", 5e3, 250e6, 0, 10e3, 10e6, SDR_AM, 10e3, 5e6, 0, 0 },
    [SB_VLF]  = { "VLF", 5e3, 148.5e3, 0, 100, 77.5e3, SDR_CW, 500, 50e3, 0, 0 },
    [SB_LW]   = { "Long Wave", 148.5e3, 283.5e3, 153e3, 9e3, 198e3, SDR_AM, 10e3, 200e3, 0, 0 },
    [SB_MW]   = { "Medium Wave", 526.5e3, 1606.5e3, 531e3, 9e3, 900e3, SDR_AM, 10e3, 1e6, 0, 0 },
    [SB_SW]   = { "Shortwave", 2.3e6, 26.1e6, 0, 5e3, 9.65e6, SDR_AM, 10e3, 500e3, 0, 11 },
    [SB_HAM]  = { "Amateur", 1.81e6, 146e6, 0, 100, 7.1e6, SDR_LSB, 2.8e3, 100e3, 11, 12 },
    [SB_CB]   = { "CB Radio", 26.965e6, 27.405e6, 26.965e6, 10e3, 27.185e6, SDR_NFM, 12.5e3, 500e3, 0, 0 },
    [SB_FM]   = { "FM Radio", 87.5e6, 108e6, 87.5e6, 100e3, 100e6, SDR_FM, 200e3, 5e6, 0, 0 },
    [SB_AIR]  = { "Air Band", 118e6, 137e6, 118e6, 25e3 / 3, 121.5e6, SDR_AM, 8e3, 2e6, 0, 0 },
    [SB_SAT]  = { "Weather Sat", 137e6, 138e6, 137e6, 12.5e3, 137.1e6, SDR_NFM, 40e3, 1e6, 0, 0 },
    [SB_SEA]  = { "Marine", 156e6, 162.025e6, 156e6, 25e3, 156.8e6, SDR_NFM, 16e3, 2e6, 0, 0 },
};
static const sb_seg_t SCOPE_SEG[] = {
    { "75 m", 3.9e6, 4e6, SDR_AM }, { "60 m", 4.75e6, 5.06e6, SDR_AM }, { "49 m", 5.9e6, 6.2e6, SDR_AM }, { "41 m", 7.2e6, 7.45e6, SDR_AM },
    { "31 m", 9.4e6, 9.9e6, SDR_AM }, { "25 m", 11.6e6, 12.1e6, SDR_AM }, { "22 m", 13.57e6, 13.87e6, SDR_AM }, { "19 m", 15.1e6, 15.83e6, SDR_AM },
    { "16 m", 17.48e6, 17.9e6, SDR_AM }, { "13 m", 21.45e6, 21.85e6, SDR_AM }, { "11 m", 25.67e6, 26.1e6, SDR_AM },
    { "160 m", 1.81e6, 2e6, SDR_LSB }, { "80 m", 3.5e6, 3.8e6, SDR_LSB }, { "60 m", 5.3515e6, 5.3665e6, SDR_USB }, { "40 m", 7e6, 7.2e6, SDR_LSB },
    { "30 m", 10.1e6, 10.15e6, SDR_CW }, { "20 m", 14e6, 14.35e6, SDR_USB }, { "17 m", 18.068e6, 18.168e6, SDR_USB }, { "15 m", 21e6, 21.45e6, SDR_USB },
    { "12 m", 24.89e6, 24.99e6, SDR_USB }, { "10 m", 28e6, 29.7e6, SDR_USB }, { "6 m", 50e6, 52e6, SDR_USB }, { "2 m", 144e6, 146e6, SDR_NFM },
};

/* what an RTL-SDR stick receives: 24 to 1766 MHz */
static const sb_band_t STICK[SB_N] = {
    [SB_FREE] = { "Free", 24e6, 1766e6, 0, 12.5e3, 145e6, SDR_NFM, 12.5e3, 2e6, 0, 0 },
    [1]       = { "CB Radio", 26.965e6, 27.405e6, 26.965e6, 10e3, 27.185e6, SDR_NFM, 12.5e3, 500e3, 0, 0 },
    [2]       = { "Amateur", 28e6, 1300e6, 0, 12.5e3, 145.5e6, SDR_NFM, 12.5e3, 2e6, 0, 6 },
    [3]       = { "PMR 446", 446e6, 446.2e6, 446.00625e6, 12.5e3, 446.00625e6, SDR_NFM, 12.5e3, 500e3, 0, 0 },
    [4]       = { "433 MHz", 433.05e6, 434.79e6, 433.05e6, 12.5e3, 433.925e6, SDR_NFM, 25e3, 2e6, 0, 0 },
    [5]       = { "868 MHz", 863e6, 870e6, 863e6, 25e3, 868.3e6, SDR_NFM, 25e3, 5e6, 0, 0 },
    [6]       = { "Air Band UHF", 225e6, 400e6, 225e6, 25e3, 243e6, SDR_AM, 10e3, 5e6, 0, 0 },
    [SB_FM]   = { "FM Radio", 87.5e6, 108e6, 87.5e6, 100e3, 100e6, SDR_FM, 200e3, 5e6, 0, 0 },
    [8]       = { "Air Band", 118e6, 137e6, 118e6, 25e3 / 3, 121.5e6, SDR_AM, 8e3, 2e6, 0, 0 },
    [9]       = { "Weather Sat", 137e6, 138e6, 137e6, 12.5e3, 137.1e6, SDR_NFM, 40e3, 1e6, 0, 0 },
    [10]      = { "Marine", 156e6, 162.025e6, 156e6, 25e3, 156.8e6, SDR_NFM, 16e3, 2e6, 0, 0 },
};
static const sb_seg_t STICK_SEG[] = {
    { "10 m", 28e6, 29.7e6, SDR_USB }, { "6 m", 50e6, 52e6, SDR_USB }, { "4 m", 70e6, 70.5e6, SDR_NFM }, { "2 m", 144e6, 146e6, SDR_NFM },
    { "70 cm", 430e6, 440e6, SDR_NFM }, { "23 cm", 1240e6, 1300e6, SDR_NFM },
};
const sb_band_t *SB_BAND = SCOPE;
const sb_seg_t *SB_SEG = SCOPE_SEG;
void sb_use(int rtl) { SB_BAND = rtl ? STICK : SCOPE; SB_SEG = rtl ? STICK_SEG : SCOPE_SEG; }
