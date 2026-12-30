#pragma once

#include "../gtav_script_call.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace gtav::menu {

struct MenuIcon {
  uint32_t pc;
  uint8_t icon;
};

struct MenuIconScript {
  uint32_t hash, code_len;
  std::span<const MenuIcon> icons;

  consteval MenuIconScript(std::string_view name, uint32_t length, std::span<const MenuIcon> of)
      : hash(script::Joaat(name)), code_len(length), icons(of) {}
};

inline constexpr MenuIcon kAltruistCult[] = {
    {0x000ED4, 30}, {0x000EE3, 31},
};
inline constexpr MenuIcon kAmArmwrestling[] = {
    {0x0038A4, 30}, {0x028211, 30}, {0x0288B6, 30},
};
inline constexpr MenuIcon kAmContactRequests[] = {
    {0x00A0D2, 30}, {0x00A0DD, 31}, {0x00A3B0, 30}, {0x00A3BB, 31}, {0x00AC5A, 30}, {0x00AC65, 31}, {0x00AD8F, 30},
    {0x00AD9A, 31}, {0x00AEC4, 30}, {0x00AECF, 31}, {0x00B17C, 30}, {0x00B187, 31}, {0x00FAE0, 30}, {0x00FAEB, 31},
    {0x010C7C, 30}, {0x010C87, 31}, {0x010DBF, 30}, {0x010DCA, 31}, {0x010EFF, 30}, {0x010F0A, 31}, {0x011C84, 30},
    {0x011C8F, 31}, {0x011D95, 30}, {0x011DA0, 31}, {0x0122A9, 30}, {0x0122B4, 31}, {0x012440, 30}, {0x01244B, 31},
    {0x012954, 30}, {0x01295F, 31}, {0x012FDC, 30}, {0x012FE7, 31}, {0x01321F, 30}, {0x01322A, 31}, {0x0132A3, 30},
    {0x0132AE, 31}, {0x013CA3, 30}, {0x013CAE, 31},
};
inline constexpr MenuIcon kAmDarts[] = {
    {0x005A2F, 30}, {0x033B89, 30}, {0x033C6F, 31}, {0x033C75, 30},
};
inline constexpr MenuIcon kAmHeliTaxi[] = {
    {0x006BCB, 30}, {0x006C4D, 31},
};
inline constexpr MenuIcon kAmHoldUp[] = {
    {0x009AFF, 30}, {0x009B0A, 31}, {0x009B8F, 30}, {0x009B9A, 31},
};
inline constexpr MenuIcon kAmMpPropertyExt[] = {
    {0x016B46, 30}, {0x016B51, 31}, {0x01CB20, 30}, {0x01CB2B, 31}, {0x01CCDA, 30}, {0x01CCE5, 31}, {0x01CFCC, 30},
    {0x01CFD7, 31}, {0x01D09B, 30}, {0x01D0A6, 31}, {0x01D1E1, 30}, {0x01D1EC, 31},
};
inline constexpr MenuIcon kAmMpPropertyInt[] = {
    {0x03579E, 30}, {0x0357A9, 31}, {0x03604A, 30}, {0x036055, 31}, {0x03ACD0, 30}, {0x03ACDE, 30}, {0x03ACE9, 31},
    {0x03B20F, 31}, {0x03B23B, 31}, {0x03B25A, 31}, {0x03B268, 30}, {0x03B273, 31},
};
inline constexpr MenuIcon kAmPiMenu[] = {
    {0x052042, 30}, {0x052063, 30}, {0x052071, 30}, {0x05209F, 30}, {0x0520AD, 30}, {0x0520C2, 30}, {0x0520D7, 30},
    {0x052113, 30}, {0x052121, 30}, {0x052140, 30}, {0x05214E, 30}, {0x05215C, 30}, {0x05234B, 31},
};
inline constexpr MenuIcon kAmTaxi[] = {
    {0x002955, 30}, {0x00298A, 31}, {0x00299E, 30}, {0x002A1A, 31}, {0x002A2E, 30},
};
inline constexpr MenuIcon kAssassinConstruction[] = {
    {0x003D95, 30},
};
inline constexpr MenuIcon kAssassinValet[] = {
    {0x00727C, 30},
};
inline constexpr MenuIcon kBj[] = {
    {0x0021E1, 30}, {0x002204, 30}, {0x002270, 30}, {0x00269D, 30}, {0x002B23, 30}, {0x002B32, 31}, {0x004115, 30},
    {0x004180, 30}, {0x0041DB, 30}, {0x00425D, 31}, {0x004285, 30}, {0x004316, 31}, {0x004339, 31},
};
inline constexpr MenuIcon kCarmodShop[] = {
    {0x0649D0, 30}, {0x0649E2, 30}, {0x0649ED, 31}, {0x077A9E, 30}, {0x077AA9, 31}, {0x07B590, 30}, {0x07B59B, 31},
    {0x07B816, 30}, {0x07B821, 31}, {0x07B848, 30}, {0x07B853, 31}, {0x07E14E, 30}, {0x07E159, 31}, {0x07E212, 30},
    {0x07E21D, 31}, {0x07EB7E, 30}, {0x07EB89, 31}, {0x0818F3, 30}, {0x0818FE, 31}, {0x08567D, 30}, {0x08569D, 30},
    {0x0856AB, 30}, {0x0856B6, 31}, {0x089685, 30}, {0x089697, 31}, {0x0896C8, 30}, {0x0896D3, 31}, {0x08A57A, 30},
    {0x08A585, 31}, {0x08A5AC, 30}, {0x08A5B7, 31}, {0x08AA91, 30}, {0x08AA9C, 31}, {0x08AB0C, 30}, {0x08AB17, 31},
};
inline constexpr MenuIcon kClothesShopMp[] = {
    {0x02CBE9, 30}, {0x02CBF4, 31}, {0x0570D9, 30}, {0x0570E4, 31}, {0x057102, 30}, {0x05710E, 31}, {0x057218, 30},
    {0x057224, 31}, {0x0573B7, 30}, {0x0573C3, 31}, {0x0574DE, 30}, {0x0574EA, 31}, {0x0577F3, 30}, {0x0577FF, 31},
    {0x058455, 30}, {0x058464, 30}, {0x058470, 31},
};
inline constexpr MenuIcon kClothesShopSp[] = {
    {0x039757, 30}, {0x039762, 31}, {0x0620D4, 30}, {0x0620DF, 31}, {0x0620FD, 30}, {0x062108, 31}, {0x06220D, 30},
    {0x062218, 31}, {0x0623A4, 30}, {0x0623AF, 31}, {0x0624C6, 30}, {0x0624D1, 31}, {0x0627D3, 30}, {0x0627DE, 31},
    {0x063421, 30}, {0x06342F, 30}, {0x06343A, 31},
};
inline constexpr MenuIcon kCreator[] = {
    {0x000B6C, 30}, {0x000B81, 31}, {0x000B94, 30}, {0x000B9F, 31},
};
inline constexpr MenuIcon kDarts[] = {
    {0x00213E, 30}, {0x00215E, 31}, {0x0024C3, 30}, {0x0024E3, 31}, {0x0060AA, 30}, {0x0173CC, 30}, {0x0174B2, 31},
    {0x0174B8, 30}, {0x01B3CD, 30}, {0x01B3D8, 31}, {0x01BE21, 30}, {0x01BE2C, 31},
};
inline constexpr MenuIcon kDrf1[] = {
    {0x0004CC, 30}, {0x0004D9, 31},
};
inline constexpr MenuIcon kDrf2[] = {
    {0x0004CC, 30}, {0x0004D9, 31},
};
inline constexpr MenuIcon kDrf5[] = {
    {0x0004CC, 30}, {0x0004D9, 31},
};
inline constexpr MenuIcon kFinaleEndgame[] = {
    {0x046FD7, 30},
};
inline constexpr MenuIcon kFmBjRaceControler[] = {
    {0x06195E, 31}, {0x0619AA, 30}, {0x0619B8, 30}, {0x0619FD, 30}, {0x061A13, 30}, {0x061A26, 30}, {0x061A39, 31},
    {0x061A81, 31}, {0x0632E1, 31}, {0x063333, 31}, {0x06353B, 31}, {0x06359A, 30}, {0x0635B8, 31}, {0x0AAA4F, 30},
    {0x0AAA60, 31}, {0x0AAB14, 30}, {0x0AAB25, 31},
};
inline constexpr MenuIcon kFmCaptureCreator[] = {
    {0x08865B, 30}, {0x088674, 30}, {0x08868D, 30}, {0x0886A7, 30}, {0x0886BD, 31}, {0x0886D6, 31}, {0x088919, 30},
};
inline constexpr MenuIcon kFmDeathmatchControler[] = {
    {0x04B741, 31}, {0x04B78D, 30}, {0x04B79B, 30}, {0x04B7E0, 30}, {0x04B7F6, 30}, {0x04B809, 30}, {0x04B81C, 31},
    {0x04B864, 31}, {0x04D147, 31}, {0x04D199, 31}, {0x04D3A1, 31}, {0x04D400, 30}, {0x04D41E, 31}, {0x0BB8BC, 30},
    {0x0BB8CE, 31}, {0x0BB983, 30}, {0x0BB995, 31},
};
inline constexpr MenuIcon kFmDeathmatchCreator[] = {
    {0x0CA054, 30}, {0x0CA06D, 30}, {0x0CA086, 30}, {0x0CA0A0, 30}, {0x0CA0B6, 31}, {0x0CA0CF, 31}, {0x0CA312, 30},
};
inline constexpr MenuIcon kFmHordeControler[] = {
    {0x04C7F6, 31}, {0x04C842, 30}, {0x04C850, 30}, {0x04C895, 30}, {0x04C8AB, 30}, {0x04C8BE, 30}, {0x04C8D1, 31},
    {0x04C919, 31}, {0x04E363, 31}, {0x04E3B5, 31}, {0x04E5B6, 31}, {0x04E615, 30}, {0x04E633, 31}, {0x09BE11, 30},
    {0x09BE22, 31}, {0x09BED6, 30}, {0x09BEE7, 31},
};
inline constexpr MenuIcon kFmImpromptuDmControler[] = {
    {0x04180B, 31}, {0x041857, 30}, {0x041865, 30}, {0x0418AA, 30}, {0x0418C0, 30}, {0x0418D3, 30}, {0x0418E6, 31},
    {0x04192E, 31}, {0x043268, 31}, {0x0432BA, 31}, {0x0434C2, 31}, {0x043521, 30}, {0x04353F, 31}, {0x0B75C6, 30},
    {0x0B75D8, 31}, {0x0B768D, 30}, {0x0B769F, 31},
};
inline constexpr MenuIcon kFmLtsCreator[] = {
    {0x087C56, 30}, {0x087C6F, 30}, {0x087C88, 30}, {0x087CA2, 30}, {0x087CB8, 31}, {0x087CD1, 31}, {0x087F14, 30},
};
inline constexpr MenuIcon kFmMissionController[] = {
    {0x09E8AF, 30}, {0x09E8C1, 31}, {0x09E977, 30}, {0x09E989, 31}, {0x0A99CA, 31}, {0x0A9A19, 30}, {0x0A9A28, 30},
    {0x0A9A6E, 30}, {0x0A9A85, 30}, {0x0A9A99, 30}, {0x0A9AAD, 31}, {0x0A9AF8, 31}, {0x0AB0C5, 31}, {0x0AB11A, 31},
    {0x0AB332, 31}, {0x0AB395, 30}, {0x0AB3B4, 31}, {0x1454D8, 30}, {0x1454E4, 31}, {0x1455BD, 30}, {0x1455C9, 31},
    {0x1469CD, 30}, {0x1469D9, 31}, {0x17CB44, 30},
};
inline constexpr MenuIcon kFmRaceControler[] = {
    {0x0639AE, 31}, {0x0639FA, 30}, {0x063A08, 30}, {0x063A4D, 30}, {0x063A63, 30}, {0x063A76, 30}, {0x063A89, 31},
    {0x063AD1, 31}, {0x065340, 31}, {0x065392, 31}, {0x06559A, 31}, {0x0655F9, 30}, {0x065617, 31}, {0x0ABF40, 30},
    {0x0ABF51, 31}, {0x0AC005, 30}, {0x0AC016, 31},
};
inline constexpr MenuIcon kFmRaceCreator[] = {
    {0x0D339A, 30}, {0x0D33B3, 30}, {0x0D33CC, 30}, {0x0D33E6, 30}, {0x0D33FC, 31}, {0x0D3415, 31}, {0x0D3658, 30},
};
inline constexpr MenuIcon kFmmcLauncher[] = {
    {0x02418D, 31}, {0x0D0CFE, 31}, {0x10BD74, 31}, {0x10BDD6, 30}, {0x10BDE9, 30}, {0x10BEC3, 30}, {0x10BED6, 30},
    {0x10BEF7, 30}, {0x10BF21, 30}, {0x10BF41, 31}, {0x10BFE3, 31}, {0x10BFF3, 30}, {0x10C037, 31}, {0x10C047, 30},
    {0x10C06D, 31}, {0x10C0BF, 30}, {0x10C0D2, 30}, {0x10C15B, 31}, {0x10C1BD, 30}, {0x10C1D0, 30}, {0x117158, 31},
    {0x1171B3, 31}, {0x1171F6, 31}, {0x117251, 30}, {0x11B88A, 31}, {0x11B8CD, 30}, {0x11B8DD, 31},
};
inline constexpr MenuIcon kFmmcPlaylistController[] = {
    {0x05BBBD, 30}, {0x05BBD6, 30},
};
inline constexpr MenuIcon kFreemode[] = {
    {0x0C02E7, 30}, {0x0C0333, 31}, {0x139DA1, 30}, {0x139DB9, 30}, {0x139F5D, 31}, {0x139FBA, 30}, {0x139FD2, 30},
    {0x13A30C, 30}, {0x13A324, 30}, {0x13A38E, 30}, {0x13A3A6, 30}, {0x13A410, 30}, {0x13A428, 30}, {0x13A60D, 30},
    {0x13A625, 30}, {0x13B08B, 30}, {0x13B17A, 31},
};
inline constexpr MenuIcon kGolf[] = {
    {0x0537CF, 30}, {0x0537DF, 31},
};
inline constexpr MenuIcon kGunclubShop[] = {
    {0x0563A1, 31}, {0x05690E, 30}, {0x05691C, 30}, {0x05692A, 30}, {0x056935, 31}, {0x056A94, 30}, {0x056A9F, 31},
    {0x05740B, 30}, {0x057427, 30}, {0x057443, 30}, {0x05744E, 31},
};
inline constexpr MenuIcon kHairdoShopMp[] = {
    {0x0145A7, 30}, {0x0145B2, 31}, {0x021D4B, 30}, {0x021D56, 31}, {0x021F58, 30}, {0x021F63, 31}, {0x0221AB, 30},
    {0x0221B6, 31}, {0x022E6C, 30}, {0x022E77, 31},
};
inline constexpr MenuIcon kHairdoShopSp[] = {
    {0x02C544, 30}, {0x02C54F, 31}, {0x03D918, 30}, {0x03D923, 31}, {0x03DB25, 30}, {0x03DB30, 31}, {0x03DD78, 30},
    {0x03DD83, 31}, {0x03EA39, 30}, {0x03EA44, 31},
};
inline constexpr MenuIcon kHuntingAmbient[] = {
    {0x0017A0, 30}, {0x0017FF, 30}, {0x00186F, 30}, {0x00B977, 30}, {0x00B99F, 31}, {0x00BA00, 30}, {0x00BA63, 30},
    {0x00BA8B, 31}, {0x02CE67, 30},
};
inline constexpr MenuIcon kLauncherRacing[] = {
    {0x005A64, 30}, {0x005A6F, 31},
};
inline constexpr MenuIcon kMgRaceToPoint[] = {
    {0x00E66F, 30}, {0x00E685, 30}, {0x00E69B, 30}, {0x00E6B1, 30}, {0x00E6BC, 31}, {0x00E6F1, 31}, {0x00F960, 30},
    {0x00F96B, 31},
};
inline constexpr MenuIcon kMissionRace[] = {
    {0x008542, 30}, {0x008551, 31}, {0x016B86, 30},
};
inline constexpr MenuIcon kOffroadRaces[] = {
    {0x000FB4, 30}, {0x00642D, 30}, {0x008224, 30}, {0x008233, 31}, {0x026CDD, 31}, {0x026D86, 30}, {0x026DC2, 30},
    {0x026E18, 30}, {0x026EA7, 30},
};
inline constexpr MenuIcon kPbProstitute[] = {
    {0x00C44C, 30},
};
inline constexpr MenuIcon kPiMenu[] = {
    {0x02414B, 30}, {0x024190, 30},
};
inline constexpr MenuIcon kPilotSchool[] = {
    {0x01F31C, 30}, {0x01F32A, 31}, {0x01F33B, 30}, {0x01F349, 31}, {0x025574, 30}, {0x025583, 31}, {0x02A0A7, 30},
    {0x042BB1, 31}, {0x042BD9, 31}, {0x042D34, 31}, {0x042D8F, 30}, {0x042D9D, 31}, {0x04527E, 31}, {0x0452D9, 30},
    {0x0452E7, 31},
};
inline constexpr MenuIcon kPilotSchoolMp[] = {
    {0x0069DF, 30}, {0x0069ED, 31}, {0x0069FE, 30}, {0x006A0C, 31}, {0x012E94, 30}, {0x012ECE, 31}, {0x012EE4, 31},
    {0x012F58, 30}, {0x012F68, 31}, {0x01973D, 30}, {0x030E56, 31}, {0x030E75, 31}, {0x03BB48, 31}, {0x03BBA0, 30},
    {0x03BBAE, 31}, {0x03E277, 31}, {0x03E2CF, 30}, {0x03E2DD, 31},
};
inline constexpr MenuIcon kRangeModern[] = {
    {0x000EAC, 30}, {0x000EBA, 31}, {0x028AEF, 30}, {0x028AFD, 31}, {0x02B8EE, 30}, {0x02B905, 31}, {0x02B922, 31},
    {0x02F31B, 31}, {0x02F365, 31}, {0x02F3A3, 31},
};
inline constexpr MenuIcon kRangeModernMp[] = {
    {0x024E88, 30}, {0x0265DC, 31}, {0x026613, 30}, {0x02661E, 31}, {0x02663C, 31}, {0x027575, 31}, {0x027A5A, 30},
    {0x02E3FC, 30}, {0x02E407, 31}, {0x0342E0, 30}, {0x0342EB, 31}, {0x034319, 31}, {0x03434F, 30}, {0x034361, 31},
    {0x03436F, 31}, {0x034395, 31}, {0x0344BD, 30}, {0x0344C8, 31}, {0x034629, 30}, {0x034634, 31}, {0x034727, 30},
    {0x034732, 31}, {0x0347FF, 30}, {0x03480A, 31}, {0x0348D2, 30}, {0x0348DD, 31}, {0x034B3A, 30}, {0x034B45, 31},
    {0x034C7A, 30}, {0x034C85, 31}, {0x03EC72, 31}, {0x03ECA3, 30}, {0x03ECAE, 31}, {0x03ECCC, 31}, {0x03F661, 31},
    {0x03FAE1, 31}, {0x03FE8D, 31}, {0x03FEAF, 31}, {0x049A1D, 30},
};
inline constexpr MenuIcon kShoprobberies[] = {
    {0x003851, 30}, {0x00385C, 31},
};
inline constexpr MenuIcon kShrinkletter[] = {
    {0x00026E, 30},
};
inline constexpr MenuIcon kStuntPlaneRaces[] = {
    {0x001740, 30}, {0x003699, 30}, {0x0036A8, 31}, {0x0054CF, 30}, {0x0054DE, 31}, {0x0056D8, 30}, {0x0056E7, 31},
    {0x007A67, 30}, {0x007A76, 31}, {0x00F15F, 30}, {0x00F16E, 31}, {0x01C361, 31}, {0x01C38B, 31}, {0x01C427, 31},
    {0x01C47A, 30}, {0x01C487, 31},
};
inline constexpr MenuIcon kTattooShop[] = {
    {0x0310C3, 30}, {0x0310CE, 31}, {0x031122, 30}, {0x031146, 30}, {0x031154, 30}, {0x03115F, 31},
};
inline constexpr MenuIcon kTaxiservice[] = {
    {0x00292A, 30}, {0x002942, 31}, {0x002957, 30}, {0x00296D, 30}, {0x00299B, 31}, {0x0029B0, 30},
};
inline constexpr MenuIcon kTennis[] = {
    {0x013B26, 31}, {0x013F9B, 30}, {0x019AEC, 30}, {0x019AF7, 31}, {0x042743, 31}, {0x042789, 31}, {0x0427D3, 31},
};
inline constexpr MenuIcon kTennisNetworkMp[] = {
    {0x00203C, 30}, {0x02A6F1, 30},
};
inline constexpr MenuIcon kTraffickAir[] = {
    {0x003BE3, 30},
};
inline constexpr MenuIcon kTraffickGround[] = {
    {0x00276C, 30},
};
inline constexpr MenuIcon kTriathlonsp[] = {
    {0x02A4FA, 30}, {0x02A585, 30}, {0x02F171, 30}, {0x03012C, 30}, {0x03013B, 31}, {0x031AE3, 30}, {0x031B30, 30},
    {0x031BB7, 30}, {0x031C83, 31}, {0x031CC1, 31}, {0x031D1C, 31}, {0x031D8A, 30},
};
inline constexpr MenuIcon kVehicleGenController[] = {
    {0x003AF6, 30}, {0x003B01, 31}, {0x003CB6, 30}, {0x003CC1, 31}, {0x003DB3, 30}, {0x003DBE, 31}, {0x01435E, 30},
    {0x014369, 31}, {0x0144A5, 30}, {0x0144B0, 31},
};
inline constexpr MenuIcon kWardrobeMp[] = {
    {0x033271, 30}, {0x03327C, 31}, {0x033299, 30}, {0x0332A4, 31}, {0x0333F8, 30}, {0x033403, 31}, {0x0334DE, 30},
    {0x0334E9, 31}, {0x0336CD, 30}, {0x0336D8, 31}, {0x033915, 30}, {0x033920, 31}, {0x0340BD, 30}, {0x0340C8, 31},
};
inline constexpr MenuIcon kWardrobeSp[] = {
    {0x03D6D2, 30}, {0x03D6DD, 31}, {0x03D6FA, 30}, {0x03D705, 31}, {0x03D859, 30}, {0x03D864, 31}, {0x03D93F, 30},
    {0x03D94A, 31}, {0x03DB2E, 30}, {0x03DB39, 31}, {0x03DD76, 30}, {0x03DD81, 31}, {0x03E51D, 30}, {0x03E528, 31},
};

inline constexpr MenuIconScript kMenuIconScripts[] = {
    {"altruist_cult", 29381, kAltruistCult},
    {"am_armwrestling", 231203, kAmArmwrestling},
    {"am_contact_requests", 125160, kAmContactRequests},
    {"am_darts", 239931, kAmDarts},
    {"am_heli_taxi", 35988, kAmHeliTaxi},
    {"am_hold_up", 83008, kAmHoldUp},
    {"am_mp_property_ext", 178875, kAmMpPropertyExt},
    {"am_mp_property_int", 745235, kAmMpPropertyInt},
    {"am_pi_menu", 380842, kAmPiMenu},
    {"am_taxi", 72204, kAmTaxi},
    {"assassin_construction", 100432, kAssassinConstruction},
    {"assassin_valet", 103383, kAssassinValet},
    {"bj", 128664, kBj},
    {"carmod_shop", 722063, kCarmodShop},
    {"clothes_shop_mp", 716502, kClothesShopMp},
    {"clothes_shop_sp", 686053, kClothesShopSp},
    {"creator", 253986, kCreator},
    {"darts", 129016, kDarts},
    {"drf1", 117010, kDrf1},
    {"drf2", 117010, kDrf2},
    {"drf5", 117010, kDrf5},
    {"finale_endgame", 296782, kFinaleEndgame},
    {"fm_bj_race_controler", 817100, kFmBjRaceControler},
    {"fm_capture_creator", 783960, kFmCaptureCreator},
    {"fm_deathmatch_controler", 865113, kFmDeathmatchControler},
    {"fm_deathmatch_creator", 1029031, kFmDeathmatchCreator},
    {"fm_horde_controler", 660820, kFmHordeControler},
    {"fm_impromptu_dm_controler", 846019, kFmImpromptuDmControler},
    {"fm_lts_creator", 781428, kFmLtsCreator},
    {"fm_mission_controller", 1934181, kFmMissionController},
    {"fm_race_controler", 825101, kFmRaceControler},
    {"fm_race_creator", 1123738, kFmRaceCreator},
    {"fmmc_launcher", 1241563, kFmmcLauncher},
    {"fmmc_playlist_controller", 391820, kFmmcPlaylistController},
    {"freemode", 1595106, kFreemode},
    {"golf", 538762, kGolf},
    {"gunclub_shop", 410174, kGunclubShop},
    {"hairdo_shop_mp", 462723, kHairdoShopMp},
    {"hairdo_shop_sp", 393845, kHairdoShopSp},
    {"hunting_ambient", 247864, kHuntingAmbient},
    {"launcher_racing", 41144, kLauncherRacing},
    {"mg_race_to_point", 72977, kMgRaceToPoint},
    {"mission_race", 159202, kMissionRace},
    {"offroad_races", 280641, kOffroadRaces},
    {"pb_prostitute", 71392, kPbProstitute},
    {"pi_menu", 157866, kPiMenu},
    {"pilot_school", 286064, kPilotSchool},
    {"pilot_school_mp", 291867, kPilotSchoolMp},
    {"range_modern", 268954, kRangeModern},
    {"range_modern_mp", 499873, kRangeModernMp},
    {"shoprobberies", 75857, kShoprobberies},
    {"shrinkletter", 7568, kShrinkletter},
    {"stunt_plane_races", 124567, kStuntPlaneRaces},
    {"tattoo_shop", 416727, kTattooShop},
    {"taxiservice", 61096, kTaxiservice},
    {"tennis", 319608, kTennis},
    {"tennis_network_mp", 497909, kTennisNetworkMp},
    {"traffick_air", 109192, kTraffickAir},
    {"traffick_ground", 106209, kTraffickGround},
    {"triathlonsp", 327769, kTriathlonsp},
    {"vehicle_gen_controller", 110201, kVehicleGenController},
    {"wardrobe_mp", 499746, kWardrobeMp},
    {"wardrobe_sp", 494350, kWardrobeSp},
};

}  // namespace gtav::menu
