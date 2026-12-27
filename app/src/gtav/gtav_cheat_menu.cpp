#include "gtav_cheat_menu.h"

#include "game_menu.h"
#include "gtav_cheats.h"
#include "gtav_words.h"
#include "menu/switch_buttons.h"
#include "mods/gtav_mods_menu.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_drawer.h>
#if REX_PLATFORM_SWITCH
#include <rex/ui/switch_imgui_input.h>
#endif
#include <rex/ui/keybinds.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/virtual_key.h>
#include <rex/ui/windowed_app_context.h>

#include <deque>
#include <mutex>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_debug_menu, false, "GTAV",
                    "Test builds: the test places and the place to the log on the game menu's Cheats tab");

namespace {

using gtav::In;
using gtav::Words;
using Setting = blur::GameMenuDialog::Setting;

struct Item {
  Words label;
  std::string command;
};

std::mutex g_mutex;
std::deque<std::string> g_commands;
rex::ui::WindowInputListener* g_input = nullptr;

const Words kCodeHelp = {
    "The game's own Xbox 360 cheat code, entered for you: the game applies it by its own rules, as when typed on "
    "the pad",
    "Код игры с Xbox 360, введённый за вас: игра включает его по своим правилам, как при вводе с пульта",
    "替您输入游戏自带的 Xbox 360 作弊码：和用手柄输入一样，按游戏自己的规则生效"};
const Words kTrainerHelp = {"As in the PC trainers, by the rules of the game's codes: refused when they would be",
                           "Как в трейнерах для ПК, по правилам кодов игры: нельзя там, где нельзя коды",
                           "和 PC 修改器一样，但遵守游戏作弊码的规则：不能用作弊码时也不能用"};
const Words kCharacterHelp = {
    "Free roam only, when the game's character wheel would allow a switch; the hero waits unseen and comes back "
    "before a mission, a save, an arrest and on the character wheel, and takes a death in your place",
    "Только в свободной игре и когда игра разрешила бы колесо героев; герой ждёт невидимым и возвращается перед "
    "миссией, сохранением, арестом и по колесу героев, а смерть забирает на себя",
    "只能在自由活动中、游戏允许切换主角时使用；主角会隐身等待，在任务、存档、被捕之前或打开角色轮盘时回来，死亡也由主角承担"};
const Words kHeroHelp = {
    "The hero as he was: clothes, weapons, health; what the character picked up or spent stays with the character",
    "Герой как был: одежда, оружие, здоровье; подобранное и потраченное персонажем к герою не переходит",
    "主角恢复原样：服装、武器、生命值；该角色捡到或用掉的东西不会转给主角"};
const Words kToggleHelp = {"Holds until turned off, the game restarts or the rules of the game's codes end it (missions)",
                          "Действует, пока не выключить, не перезапустить игру или правила кодов игры не снимут (миссии)",
                          "一直有效，直到关闭、重新启动游戏或被游戏作弊码的规则取消（任务）"};

Setting Row(int lang, Words label, std::string key, Words help, const std::vector<Item>& items, bool instant = false) {
  Setting s;
  s.label = In(lang, label);
  s.key = std::move(key);
  s.help = In(lang, help);
  s.action = true;
  s.instant = instant;
  s.always_in_file = false;
  for (const Item& item : items)
    s.choices.push_back({In(lang, item.label), item.command, ""});
  return s;
}

Setting Toggle(int lang, Words label, std::string key, const std::string& command) {
  return Row(lang, label, std::move(key), kToggleHelp,
             {{{"Off", "Выкл.", "关"}, command + " 0"}, {{"On", "Вкл.", "开"}, command + " 1"}}, true);
}

Setting OffOnlineRow(int lang) {
  Setting row = Row(lang, gtav::cheats::kOffOnline, "gtav_cheats_off_online",
                    {"They work in the story", "Они работают в сюжете", "作弊只能在故事模式中使用"}, {});
  row.choices.push_back({"", "", ""});
  return row;
}

void AddTestRows(std::vector<Setting>& rows, int lang) {
  const Words help = {"Test builds: the run is not marked as a cheat", "Тестовые сборки: читом не отмечается",
                     "测试版：不会记为作弊"};
  rows.push_back(Row(lang, {"Test: places", "Проверка: точки", "测试：地点"}, "gtav_cheat_test_tp", help,
                     {{{"Downtown square", "Центр, площадь", "市中心广场"}, "tp 195 -933 31 351"},
                      {{"Downtown road", "Центр, дорога", "市中心道路"}, "tp 229.5 -980.5 29.5 352"},
                      {{"Night street of the bench", "Ночная улица из замера", "测速用的夜间街道"},
                       "tp 273.9 -1832.4 26.9 351"},
                      {{"Desert bushes", "Пустыня, кусты", "沙漠灌木丛"}, "tp 1747 3273 41.3 180"},
                      {{"Franklin's aunt's house, mirror", "Дом Франклина, зеркало", "富兰克林姨妈家，镜子"},
                       "tp -16.5 -1437.5 31.1"},
                      {{"Wires at the Grove Street station", "Провода у заправки, Гроув-стрит", "格罗夫街加油站的电线"},
                       "tp -50 -1780 31 135"}}));
  rows.push_back(Row(lang, {"Test: place to the log", "Проверка: место в журнал", "测试：把位置写入日志"},
                     "gtav_cheat_test_pos", help,
                     {{{"Write", "Записать", "写入"}, "pos"}}));
}

void Rows(std::vector<Setting>& rows, int lang, const std::string&) {
  rows.clear();
  if (gtav::online::Now()) {
    rows.push_back(OffOnlineRow(lang));
    return;
  }
  rows.push_back(Row(lang, {"Teleport", "Телепорт", "传送"}, "gtav_cheat_teleport",
                     {"To the marker: set a waypoint on the pause map first; in a vehicle, the vehicle goes too; by the "
                      "rules of the game's codes",
                      "К метке: сначала поставьте метку на карте паузы; в машине переносит вместе с ней; по правилам "
                      "кодов игры",
                      "传送到导航点：先在暂停菜单的地图上设定导航点；在载具里会连同载具一起传送；遵守游戏作弊码的规则"},
                     {{{"To the map marker", "К метке на карте", "地图上的导航点"}, "waypoint"},
                      {{"Michael's house", "Дом Майкла", "麦可的家"}, "go -820.0 177.0 71.7 290"},
                      {{"Franklin's aunt's house, Strawberry", "Дом Франклина, Строберри", "富兰克林姨妈家，斯卓贝利"},
                       "go -15.3 -1445.2 30.7 0"},
                      {{"Franklin's house, Vinewood Hills", "Дом Франклина, Вайнвуд-Хиллз", "富兰克林的家，好麦坞山"},
                       "go 9.1 543.2 175.8 150"},
                      {{"Trevor's trailer", "Трейлер Тревора", "崔佛的拖车"}, "go 1975.0 3812.3 32.5 30"},
                      {{"Los Santos airport", "Аэропорт Лос-Сантоса", "洛圣都国际机场"}, "go -1336.0 -3044.0 13.9"},
                      {{"Pier, Ferris wheel", "Пирс, колесо обозрения", "码头，摩天轮"}, "go -1670.7 -1125.0 13.0"},
                      {{"Vanilla Unicorn", "Ванилла Юникорн", "香草独角兽"}, "go 130.9 -1302.6 29.3 30"},
                      {{"Elysian Island", "Остров Элизиан", "安乐岛"}, "go 374.5 -2715.7 6.3 90"},
                      {{"Mount Chiliad", "Гора Чилиад", "奇力耶德山"}, "go 425.4 5614.3 766.5"},
                      {{"Fort Zancudo", "Форт-Занкудо", "桑库多堡垒"}, "go -2047.4 3132.1 32.8"},
                      {{"Sandy Shores airfield", "Аэродром Сэнди-Шорс", "沙滩海岸机场"}, "go 1747.0 3273.7 41.1"},
                      {{"McKenzie airfield", "Аэродром Маккензи", "麦肯锡机场"}, "go 2121.7 4796.3 41.1"},
                      {{"Wind farm", "Ветряки", "风车农场"}, "go 2354.0 1830.3 101.1"},
                      {{"Chumash", "Чумаш", "丘玛墟"}, "go -3192.6 1100.0 20.2"}}));
  rows.push_back(Toggle(lang, {"Always invincible", "Бессмертие навсегда", "一直无敌"}, "gtav_cheat_god", "god"));
  rows.push_back(Toggle(lang, {"Infinite ammo", "Бесконечные патроны", "无限弹药"}, "gtav_cheat_ammo", "ammo"));
  rows.push_back(Toggle(lang, {"Never wanted", "Без розыска", "不会被通缉"}, "gtav_cheat_never_wanted", "neverwanted"));
  rows.push_back(Row(lang, {"Player: game codes", "Игрок: коды игры", "玩家：游戏作弊码"}, "gtav_cheat_player", kCodeHelp,
                     {{{"Invincibility, 5 minutes", "Бессмертие на 5 минут", "无敌 5 分钟"}, "code INVINCIBILITY"},
                      {{"Max health and armor", "Здоровье и броня", "生命值和护甲全满"}, "code HEALTH_ARMOR"},
                      {{"Recharge special ability", "Зарядить способность", "补满特殊能力"}, "code ABILITY"},
                      {{"Fast run", "Быстрый бег", "快速奔跑"}, "code FAST_RUN"},
                      {{"Fast swim", "Быстрое плавание", "快速游泳"}, "code FAST_SWIM"},
                      {{"Super jump", "Суперпрыжок", "超级跳跃"}, "code SUPER_JUMP"},
                      {{"Parachute", "Парашют", "降落伞"}, "code PARACHUTE"},
                      {{"Skyfall", "Падение с неба", "从天而降"}, "code SKYFALL"},
                      {{"Drunk mode", "Опьянение", "醉酒模式"}, "code DRUNK"}}));
  rows.push_back(Row(lang, {"Weapons: game codes", "Оружие: коды игры", "武器：游戏作弊码"}, "gtav_cheat_weapons", kCodeHelp,
                     {{{"Weapons and ammo", "Оружие и патроны", "武器和弹药"}, "code WEAPONS"},
                      {{"Explosive ammo", "Взрывные пули", "爆炸子弹"}, "code EXPLOSIVE_AMMO"},
                      {{"Flaming bullets", "Огненные пули", "燃烧子弹"}, "code FLAMING_BULLETS"},
                      {{"Explosive melee", "Взрывные удары", "爆炸拳脚"}, "code EXPLOSIVE_MELEE"},
                      {{"Slow motion aim", "Замедление при прицеливании", "瞄准时慢动作"}, "code SLOWMO_AIM"}}));
  rows.push_back(Row(lang, {"Vehicles: game codes", "Транспорт: коды игры", "载具：游戏作弊码"},
                     "gtav_cheat_code_vehicles", kCodeHelp,
                     {{{"Buzzard", "Buzzard", "武装直升机"}, "code BUZZARD"},
                      {{"Comet", "Comet", "陆上彗星"}, "code COMET"},
                      {{"Sanchez", "Sanchez", "桑切斯"}, "code SANCHEZ"},
                      {{"Trashmaster", "Trashmaster", "垃圾大王"}, "code TRASHMASTER"},
                      {{"Limo", "Limo", "加长型礼车"}, "code LIMO"},
                      {{"Stunt plane", "Трюковой самолёт", "特技飞机"}, "code STUNT_PLANE"},
                      {{"Caddy", "Caddy", "高尔夫球车"}, "code CADDY"},
                      {{"Rapid GT", "Rapid GT", "疾速 GT"}, "code RAPID_GT"},
                      {{"Duster", "Duster", "洒药机"}, "code DUSTER"},
                      {{"PCJ-600", "PCJ-600", "PCJ-600"}, "code PCJ600"},
                      {{"BMX", "BMX", "BMX"}, "code BMX"}}));
  rows.push_back(Row(lang, {"Vehicles", "Транспорт", "载具"}, "gtav_cheat_vehicles", kTrainerHelp,
                     {{{"Nearest car", "Ближайшая машина", "最近的车"}, "car"},
                      {{"Adder", "Adder", "灵蛇"}, "spawn ADDER"},
                      {{"Entity XF", "Entity XF", "本质 XF"}, "spawn ENTITYXF"},
                      {{"Cheetah", "Cheetah", "猎豹"}, "spawn CHEETAH"},
                      {{"Infernus", "Infernus", "炼狱魔"}, "spawn INFERNUS"},
                      {{"Banshee", "Banshee", "女妖"}, "spawn BANSHEE"},
                      {{"Sultan", "Sultan", "王者"}, "spawn SULTAN"},
                      {{"Dominator", "Dominator", "公路霸者"}, "spawn DOMINATOR"},
                      {{"Bati 801", "Bati 801", "801 巴提"}, "spawn BATI"},
                      {{"Akuma", "Akuma", "街头恶魔"}, "spawn AKUMA"},
                      {{"Police cruiser", "Полиция", "警用巡逻车"}, "spawn POLICE"},
                      {{"Ambulance", "Скорая", "救护车"}, "spawn AMBULANCE"},
                      {{"Fire truck", "Пожарная", "消防车"}, "spawn FIRETRUK"},
                      {{"Taxi", "Такси", "出租车"}, "spawn TAXI"},
                      {{"Bus", "Автобус", "公共汽车"}, "spawn BUS"},
                      {{"Rhino tank", "Танк Rhino", "犀式坦克"}, "spawn RHINO"},
                      {{"Lazer jet", "Истребитель Lazer", "天煞战斗机"}, "spawn LAZER"},
                      {{"Frogger helicopter", "Вертолёт Frogger", "穿梭者直升机"}, "spawn FROGGER"},
                      {{"Cargobob", "Cargobob", "运兵直升机"}, "spawn CARGOBOB"}}));
  rows.push_back(Row(lang, {"Vehicle", "Машина", "当前载具"}, "gtav_cheat_vehicle", kTrainerHelp,
                     {{{"Repair and wash", "Починить и помыть", "修理并清洗"}, "repair"}}));
  rows.push_back(Row(lang, {"Character: law and army", "Персонаж: закон и армия", "角色：执法和军队"},
                     "gtav_cheat_character_law",
                     kCharacterHelp,
                     {{{"Police officer", "Полицейский", "警察"}, "character s_m_y_cop_01"},
                      {{"Policewoman", "Полицейская", "女警察"}, "character s_f_y_cop_01"},
                      {{"Sheriff's deputy", "Помощник шерифа", "副警长"}, "character s_m_y_sheriff_01"},
                      {{"Sheriff's deputy, woman", "Помощница шерифа", "女副警长"}, "character s_f_y_sheriff_01"},
                      {{"Highway patrol", "Дорожная полиция", "公路巡警"}, "character s_m_y_hwaycop_01"},
                      {{"SWAT", "Спецназ", "特警"}, "character s_m_y_swat_01"},
                      {{"FIB agent", "Агент FIB", "FIB 探员"}, "character s_m_m_fiboffice_01"},
                      {{"IAA agent", "Агент IAA", "IAA 探员"}, "character s_m_m_ciasec_01"},
                      {{"Park ranger", "Егерь", "公园管理员"}, "character s_m_y_ranger_01"},
                      {{"Prison guard", "Тюремный охранник", "监狱看守"}, "character s_m_m_prisguard_01"},
                      {{"Security guard", "Охранник", "保安"}, "character s_m_m_security_01"},
                      {{"Paramedic", "Фельдшер", "医护人员"}, "character s_m_m_paramedic_01"},
                      {{"Firefighter", "Пожарный", "消防员"}, "character s_m_y_fireman_01"},
                      {{"Lifeguard", "Спасатель", "救生员"}, "character s_m_y_baywatch_01"},
                      {{"Coast guard", "Береговая охрана", "海岸警卫队"}, "character s_m_y_uscg_01"},
                      {{"Marine", "Морпех", "海军陆战队"}, "character s_m_y_marine_03"},
                      {{"Army mechanic", "Армейский механик", "陆军机械师"}, "character s_m_y_armymech_01"},
                      {{"Merryweather", "Merryweather", "梅利威瑟"}, "character s_m_y_blackops_01"},
                      {{"Pilot", "Пилот", "飞行员"}, "character s_m_m_pilot_02"}}));
  rows.push_back(Row(lang, {"Character: gangs", "Персонаж: банды", "角色：帮派"},
                     "gtav_cheat_character_gangs", kCharacterHelp,
                     {{{"Ballas", "Баллас", "巴勒帮"}, "character g_m_y_ballaorig_01"},
                      {{"Ballas, woman", "Баллас, девушка", "巴勒帮，女"}, "character g_f_y_ballas_01"},
                      {{"Families", "Фэмилис", "帮派家族"}, "character g_m_y_famca_01"},
                      {{"Vagos", "Вагос", "维戈斯帮"}, "character g_m_y_mexgoon_01"},
                      {{"Vagos, woman", "Вагос, девушка", "维戈斯帮，女"}, "character g_f_y_vagos_01"},
                      {{"Aztecas", "Ацтекас", "阿兹提克帮"}, "character g_m_y_azteca_01"},
                      {{"Lost MC", "Lost MC", "失落摩托帮"}, "character g_m_y_lost_01"},
                      {{"Marabunta Grande", "Марабунта Гранде", "Marabunta Grande"}, "character g_m_y_salvagoon_01"},
                      {{"Korean gang", "Корейская банда", "韩国帮"}, "character g_m_y_korean_01"},
                      {{"Triads", "Триады", "三合会"}, "character g_m_m_chigoon_01"},
                      {{"Armenian mob", "Армянская мафия", "亚美尼亚帮"}, "character g_m_m_armgoon_01"},
                      {{"Robber", "Грабитель", "劫匪"}, "character s_m_y_robber_01"},
                      {{"Prisoner", "Заключённый", "囚犯"}, "character s_m_y_prisoner_01"}}));
  rows.push_back(Row(lang, {"Character: city people", "Персонаж: горожане", "角色：市民"}, "gtav_cheat_character_people",
                     kCharacterHelp,
                     {{{"Businessman", "Бизнесмен", "商人"}, "character a_m_m_business_01"},
                      {{"Businesswoman", "Бизнесвумен", "女商人"}, "character a_f_y_business_01"},
                      {{"Hipster", "Хипстер", "文艺青年"}, "character a_m_y_hipster_01"},
                      {{"Hipster, woman", "Хипстерша", "女文艺青年"}, "character a_f_y_hipster_01"},
                      {{"Beach guy", "Парень с пляжа", "海滩男子"}, "character a_m_y_beach_01"},
                      {{"Beach girl", "Девушка с пляжа", "海滩女孩"}, "character a_f_y_beach_01"},
                      {{"Bodybuilder", "Качок", "健美先生"}, "character a_m_y_musclbeac_01"},
                      {{"Tourist", "Турист", "游客"}, "character a_m_m_tourist_01"},
                      {{"Tourist, woman", "Туристка", "女游客"}, "character a_f_y_tourist_01"},
                      {{"Skater", "Скейтер", "滑板手"}, "character a_m_y_skater_01"},
                      {{"Surfer", "Сёрфер", "冲浪手"}, "character a_m_y_surfer_01"},
                      {{"Runner", "Бегун", "跑步者"}, "character a_m_y_runner_01"},
                      {{"Fitness girl", "Фитнес", "健身女孩"}, "character a_f_y_fitness_01"},
                      {{"Golfer", "Гольфист", "高尔夫球手"}, "character a_m_y_golfer_01"},
                      {{"Hillbilly", "Деревенщина", "乡下人"}, "character a_m_m_hillbilly_01"},
                      {{"Farmer", "Фермер", "农民"}, "character a_m_m_farmer_01"},
                      {{"Tramp", "Бродяга", "流浪汉"}, "character a_m_o_tramp_01"},
                      {{"Builder", "Строитель", "建筑工人"}, "character s_m_y_construct_01"},
                      {{"Dock worker", "Докер", "码头工人"}, "character s_m_y_dockwork_01"},
                      {{"Chef", "Повар", "厨师"}, "character s_m_y_chef_01"},
                      {{"Doctor", "Врач", "医生"}, "character s_m_m_doctor_01"},
                      {{"Street performer", "Уличный артист", "街头艺人"}, "character s_m_m_strperf_01"}}));
  rows.push_back(Row(lang, {"Character: special", "Персонаж: особые", "角色：特殊人物"}, "gtav_cheat_character_special",
                     kCharacterHelp,
                     {{{"Lamar", "Ламар", "拉玛"}, "character ig_lamardavis"},
                      {{"Lester", "Лестер", "莱斯特"}, "character ig_lestercrest"},
                      {{"Stretch", "Стретч", "史崔奇"}, "character ig_stretch"},
                      {{"Wade", "Уэйд", "伟德"}, "character ig_wade"},
                      {{"Ron", "Рон", "小罗"}, "character ig_nervousron"},
                      {{"Jimmy", "Джимми", "吉米"}, "character ig_jimmydisanto"},
                      {{"Amanda", "Аманда", "亚曼达"}, "character ig_amandatownley"},
                      {{"Tracey", "Трейси", "崔西"}, "character ig_tracydisanto"},
                      {{"Dave Norton", "Дэйв Нортон", "戴夫·诺顿"}, "character ig_davenorton"},
                      {{"Steve Haines", "Стив Хейнс", "史提夫·海因斯"}, "character ig_stevehains"},
                      {{"Chef", "Шеф", "大厨"}, "character ig_chef"},
                      {{"Mani", "Мани", "Mani"}, "character u_m_y_mani"},
                      {{"Jesus", "Иисус", "耶稣"}, "character u_m_m_jesus_01"},
                      {{"Impotent Rage", "Импотентная Ярость", "无能狂怒人"}, "character u_m_y_imporage"},
                      {{"Pogo the Monkey", "Обезьяна Пого", "猴子 Pogo"}, "character u_m_y_pogo_01"},
                      {{"Epsilonist", "Эпсилонист", "埃普西隆教徒"}, "character a_m_y_epsilon_01"},
                      {{"Clown", "Клоун", "小丑"}, "character s_m_y_clown_01"},
                      {{"Mime", "Мим", "默剧演员"}, "character s_m_y_mime"},
                      {{"Alien", "Пришелец", "外星人"}, "character s_m_m_movalien_01"},
                      {{"Astronaut", "Астронавт", "宇航员"}, "character s_m_m_movspace_01"},
                      {{"Zombie", "Зомби", "僵尸"}, "character u_m_y_zombie_01"}}));
  rows.push_back(Row(lang, {"Character: hero", "Персонаж: герой", "角色：主角"}, "gtav_cheat_character_hero", kHeroHelp,
                     {{{"Back to the hero", "Вернуть героя", "变回主角"}, "hero"}}));
  rows.push_back(Row(lang, {"Wanted level", "Розыск", "通缉等级"}, "gtav_cheat_wanted",
                     {"Lower and raise: the game's own Xbox 360 codes, by its rules; clear: as in the PC trainers",
                      "Меньше и больше: коды игры с Xbox 360, по её правилам; снять: как в трейнерах для ПК",
                      "降低和提高：游戏自带的 Xbox 360 作弊码，遵守游戏规则；清除：和 PC 修改器一样"},
                     {{{"Lower, game code", "Меньше, код игры", "降低，游戏作弊码"}, "code WANTED_DOWN"},
                      {{"Raise, game code", "Больше, код игры", "提高，游戏作弊码"}, "code WANTED_UP"},
                      {{"Clear", "Снять", "清除"}, "wanted"}}));
  rows.push_back(Row(lang, {"Weather", "Погода", "天气"}, "gtav_cheat_weather",
                     {"The game's: its own weather changes again", "Как в игре: погода снова меняется сама",
                      "游戏自带：天气恢复自动变化"},
                     {{{"The game's", "Как в игре", "游戏自带"}, "weathergame"},
                      {{"Extra sunny", "Ясно", "大晴天"}, "weather EXTRASUNNY"},
                      {{"Clear", "Безоблачно", "晴朗"}, "weather CLEAR"},
                      {{"Clouds", "Облачно", "多云"}, "weather CLOUDS"},
                      {{"Overcast", "Пасмурно", "阴天"}, "weather OVERCAST"},
                      {{"Rain", "Дождь", "下雨"}, "weather RAIN"},
                      {{"Thunder", "Гроза", "雷雨"}, "weather THUNDER"},
                      {{"Fog", "Туман", "雾"}, "weather FOGGY"},
                      {{"Smog", "Смог", "烟雾"}, "weather SMOG"},
                      {{"Snow", "Снег", "下雪"}, "weather SNOW"},
                      {{"Light snow", "Лёгкий снег", "小雪"}, "weather SNOWLIGHT"},
                      {{"Blizzard", "Метель", "暴风雪"}, "weather BLIZZARD"},
                      {{"Christmas", "Рождество", "圣诞节"}, "weather XMAS"}}));
  rows.push_back(Row(lang, {"Time", "Время", "时间"},
                     "gtav_cheat_time", {"The clock runs on", "Часы идут дальше", "时钟会继续走"},
                     {{{"00:00", "00:00", "00:00"}, "hour 0"},
                      {{"03:00", "03:00", "03:00"}, "hour 3"},
                      {{"06:00", "06:00", "06:00"}, "hour 6"},
                      {{"09:00", "09:00", "09:00"}, "hour 9"},
                      {{"12:00", "12:00", "12:00"}, "hour 12"},
                      {{"15:00", "15:00", "15:00"}, "hour 15"},
                      {{"18:00", "18:00", "18:00"}, "hour 18"},
                      {{"21:00", "21:00", "21:00"}, "hour 21"}}));
  rows.push_back(Row(lang, {"Stop the clock", "Остановить время", "停止时钟"}, "gtav_cheat_freeze_time",
                     {"Holds until turned off or the game restarts", "Действует, пока не выключить или не перезапустить игру",
                      "一直有效，直到关闭或重新启动游戏"},
                     {{{"Off", "Выкл.", "关"}, "freezetime 0"}, {{"On", "Вкл.", "开"}, "freezetime 1"}}, true));
  rows.push_back(Row(lang, {"World: game codes", "Мир: коды игры", "世界：游戏作弊码"}, "gtav_cheat_world", kCodeHelp,
                     {{{"Change weather", "Сменить погоду", "改变天气"}, "code WEATHER"},
                      {{"Slow motion", "Замедление", "慢动作"}, "code SLOWMO"},
                      {{"Moon gravity", "Лунная гравитация", "月球重力"}, "code MOON_GRAVITY"},
                      {{"Slidey cars", "Скользкие машины", "车辆打滑"}, "code SLIDEY_CARS"}}));
  rows.push_back(Row(lang, {"Money", "Деньги", "金钱"}, "gtav_cheat_money",
                     {"Added to the current character's money, saved with the game; by the rules of the game's codes",
                      "Добавляет деньги текущему герою, они сохраняются с игрой; по правилам кодов игры",
                      "加到当前主角的金钱里，随游戏存档；遵守游戏作弊码的规则"},
                     {{{"+$100,000", "+$100 000", "+$100,000"}, "money 100000"},
                      {{"+$1,000,000", "+$1 000 000", "+$1,000,000"}, "money 1000000"}}));
  if (REXCVAR_GET(gtav_debug_menu))
    AddTestRows(rows, lang);
}

blur::GameMenuTab Tab(int lang) {
  constexpr Words kName = {"Cheats", "Чит-меню", "作弊"};
  constexpr Words kConfirmA = {"Up/Down: choose   Left/Right: option   A: do it   L/R: tabs   +: close",
                              "Вверх/вниз: выбор   Влево/вправо: вариант   A: выполнить   L/R: вкладки   +: закрыть",
                              "上/下：选择   左/右：选项   A：执行   L/R：标签   +：关闭"};
  constexpr Words kConfirmB = {"Up/Down: choose   Left/Right: option   B: do it   L/R: tabs   +: close",
                              "Вверх/вниз: выбор   Влево/вправо: вариант   B: выполнить   L/R: вкладки   +: закрыть",
                              "上/下：选择   左/右：选项   B：执行   L/R：标签   +：关闭"};
  const bool b_confirm = gtav::menu::ButtonsByPosition() && !gtav::menu::SwapMenuAcceptCancel();
  return {In(lang, kName), In(lang, b_confirm ? kConfirmB : kConfirmA)};
}

std::string Value(const Setting& row) {
  const std::string& raw = row.choices.front().raw;
  const std::string command = raw.substr(0, raw.find(' '));
  return command + (gtav::cheats::ToggleOn(command) ? " 1" : " 0");
}

void Queue(const std::string& command) {
  if (GtavModsCommand(command)) return;
  std::lock_guard lock(g_mutex);
  g_commands.push_back(command);
  REXLOG_INFO("[cheat menu] {}", command);
}

rex::ui::VirtualKey KeyOf(const std::string& name) {
  using rex::ui::VirtualKey;
  if (name == "F8") return VirtualKey::kF8;
  if (name == "UP") return VirtualKey::kUp;
  if (name == "DOWN") return VirtualKey::kDown;
  if (name == "LEFT") return VirtualKey::kLeft;
  if (name == "RIGHT") return VirtualKey::kRight;
  if (name == "ENTER") return VirtualKey::kReturn;
  if (name == "ESCAPE") return VirtualKey::kEscape;
  if (name == "PAGEUP") return VirtualKey::kPrior;
  if (name == "PAGEDOWN") return VirtualKey::kNext;
  return VirtualKey::kNone;
}

}  // namespace

void GtavInstallCheatMenu(rex::ui::ImGuiDrawer* drawer) {
  g_input = drawer;
#if REX_PLATFORM_SWITCH
  rex::ui::nx::SetUiConfirmByPosition(gtav::menu::ButtonsByPosition() && !gtav::menu::SwapMenuAcceptCancel());
#endif
}

void GtavSetCheatMenuRows() {
  blur::SetGameMenuRows(GTAV_ONLINE_ROWS(Rows));
  blur::SetGameMenuTab(Tab);
  blur::SetGameMenuValue(Value);
  blur::SetGameMenuCommand(GTAV_ONLINE_COMMAND(Queue));
  GtavInstallModsMenu();
}

std::string GtavTakeMenuCommand() {
  std::lock_guard lock(g_mutex);
  if (g_commands.empty())
    return {};
  std::string command = std::move(g_commands.front());
  g_commands.pop_front();
  return command;
}

void GtavMenuKey(const std::string& name) {
  const rex::ui::VirtualKey key = KeyOf(name);
  rex::ui::WindowedAppContext* app = rex::Runtime::instance()->app_context();
  if (key == rex::ui::VirtualKey::kNone || !app || !g_input)
    return;
  app->CallInUIThread([key] {
    rex::ui::KeyEvent down(nullptr, key, 1, false, false, false, false, false);
    if (!rex::ui::ProcessKeyEvent(down))
      g_input->OnKeyDown(down);
    rex::ui::KeyEvent up(nullptr, key, 1, true, false, false, false, false);
    g_input->OnKeyUp(up);
  });
}
