#pragma once

#include "gtav_words.h"

#include <span>

namespace gtav::cheats {

struct Item {
  Words label;
  const char* command;
};

struct Group {
  Words title;
  std::span<const Item> items;
};

constexpr Item kRoadCars[] = {
    {{"Nearest car", "Ближайшая машина", "最近的车"}, "car"},
    {{"Adder", "Adder", "灵蛇"}, "spawn ADDER"},
    {{"Entity XF", "Entity XF", "本质 XF"}, "spawn ENTITYXF"},
    {{"Cheetah", "Cheetah", "猎豹"}, "spawn CHEETAH"},
    {{"Infernus", "Infernus", "炼狱魔"}, "spawn INFERNUS"},
    {{"Banshee", "Banshee", "女妖"}, "spawn BANSHEE"},
    {{"Sultan", "Sultan", "王者"}, "spawn SULTAN"},
    {{"Dominator", "Dominator", "公路霸者"}, "spawn DOMINATOR"},
};

constexpr Item kBikes[] = {
    {{"Bati 801", "Bati 801", "801 巴提"}, "spawn BATI"},
    {{"Akuma", "Akuma", "街头恶魔"}, "spawn AKUMA"},
};

constexpr Item kServiceCars[] = {
    {{"Police cruiser", "Полиция", "警用巡逻车"}, "spawn POLICE"},
    {{"Ambulance", "Скорая", "救护车"}, "spawn AMBULANCE"},
    {{"Fire truck", "Пожарная", "消防车"}, "spawn FIRETRUK"},
    {{"Taxi", "Такси", "出租车"}, "spawn TAXI"},
    {{"Bus", "Автобус", "公共汽车"}, "spawn BUS"},
};

constexpr Item kArmyVehicles[] = {
    {{"Rhino tank", "Танк Rhino", "犀式坦克"}, "spawn RHINO"},
    {{"Lazer jet", "Истребитель Lazer", "天煞战斗机"}, "spawn LAZER"},
    {{"Frogger helicopter", "Вертолёт Frogger", "穿梭者直升机"}, "spawn FROGGER"},
    {{"Cargobob", "Cargobob", "运兵直升机"}, "spawn CARGOBOB"},
};

constexpr Item kCodeVehicles[] = {
    {{"Buzzard", "Buzzard", "武装直升机"}, "code BUZZARD"},
    {{"Comet", "Comet", "陆上彗星"}, "code COMET"},
    {{"Sanchez", "Sanchez", "桑切斯"}, "code SANCHEZ"},
    {{"Trashmaster", "Trashmaster", "垃圾大王"}, "code TRASHMASTER"},
    {{"Limo", "Limo", "加长型礼车"}, "code LIMO"},
    {{"Stunt plane", "Трюковой самолёт", "特技飞机"}, "code STUNT_PLANE"},
    {{"Caddy", "Caddy", "高尔夫球车"}, "code CADDY"},
    {{"Rapid GT", "Rapid GT", "疾速 GT"}, "code RAPID_GT"},
    {{"Duster", "Duster", "洒药机"}, "code DUSTER"},
    {{"PCJ-600", "PCJ-600", "PCJ-600"}, "code PCJ600"},
    {{"BMX", "BMX", "BMX"}, "code BMX"},
};

constexpr Item kHomes[] = {
    {{"Michael's house", "Дом Майкла", "麦可的家"}, "go -820.0 177.0 71.7 290"},
    {{"Franklin's aunt's house, Strawberry", "Дом Франклина, Строберри", "富兰克林姨妈家，斯卓贝利"}, "go -15.3 -1445.2 30.7 0"},
    {{"Franklin's house, Vinewood Hills", "Дом Франклина, Вайнвуд-Хиллз", "富兰克林的家，好麦坞山"}, "go 9.1 543.2 175.8 150"},
    {{"Trevor's trailer", "Трейлер Тревора", "崔佛的拖车"}, "go 1975.0 3812.3 32.5 30"},
};

constexpr Item kCityPlaces[] = {
    {{"Los Santos airport", "Аэропорт Лос-Сантоса", "洛圣都国际机场"}, "go -1336.0 -3044.0 13.9"},
    {{"Pier, Ferris wheel", "Пирс, колесо обозрения", "码头，摩天轮"}, "go -1670.7 -1125.0 13.0"},
    {{"Vanilla Unicorn", "Ванилла Юникорн", "香草独角兽"}, "go 130.9 -1302.6 29.3 30"},
    {{"Elysian Island", "Остров Элизиан", "安乐岛"}, "go 374.5 -2715.7 6.3 90"},
};

constexpr Item kFarPlaces[] = {
    {{"Mount Chiliad", "Гора Чилиад", "奇力耶德山"}, "go 425.4 5614.3 766.5"},
    {{"Fort Zancudo", "Форт-Занкудо", "桑库多堡垒"}, "go -2047.4 3132.1 32.8"},
    {{"Sandy Shores airfield", "Аэродром Сэнди-Шорс", "沙滩海岸机场"}, "go 1747.0 3273.7 41.1"},
    {{"McKenzie airfield", "Аэродром Маккензи", "麦肯锡机场"}, "go 2121.7 4796.3 41.1"},
    {{"Wind farm", "Ветряки", "风车农场"}, "go 2354.0 1830.3 101.1"},
    {{"Chumash", "Чумаш", "丘玛墟"}, "go -3192.6 1100.0 20.2"},
};

constexpr Item kLawPeople[] = {
    {{"Police officer", "Полицейский", "警察"}, "character s_m_y_cop_01"},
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
    {{"Pilot", "Пилот", "飞行员"}, "character s_m_m_pilot_02"},
};

constexpr Item kGangPeople[] = {
    {{"Ballas", "Баллас", "巴勒帮"}, "character g_m_y_ballaorig_01"},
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
    {{"Prisoner", "Заключённый", "囚犯"}, "character s_m_y_prisoner_01"},
};

constexpr Item kCityPeople[] = {
    {{"Businessman", "Бизнесмен", "商人"}, "character a_m_m_business_01"},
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
    {{"Street performer", "Уличный артист", "街头艺人"}, "character s_m_m_strperf_01"},
};

constexpr Item kSpecialPeople[] = {
    {{"Lamar", "Ламар", "拉玛"}, "character ig_lamardavis"},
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
    {{"Zombie", "Зомби", "僵尸"}, "character u_m_y_zombie_01"},
};

constexpr Item kWeathers[] = {
    {{"The game's", "Как в игре", "游戏自带"}, "weathergame"},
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
    {{"Christmas", "Рождество", "圣诞节"}, "weather XMAS"},
};

constexpr Item kTestPlaces[] = {
    {{"Downtown square", "Центр, площадь", "市中心广场"}, "tp 195 -933 31 351"},
    {{"Downtown road", "Центр, дорога", "市中心道路"}, "tp 229.5 -980.5 29.5 352"},
    {{"Night street of the bench", "Ночная улица из замера", "测速用的夜间街道"}, "tp 273.9 -1832.4 26.9 351"},
    {{"Desert bushes", "Пустыня, кусты", "沙漠灌木丛"}, "tp 1747 3273 41.3 180"},
    {{"Franklin's aunt's house, mirror", "Дом Франклина, зеркало", "富兰克林姨妈家，镜子"}, "tp -16.5 -1437.5 31.1"},
    {{"Wires at the Grove Street station", "Провода у заправки, Гроув-стрит", "格罗夫街加油站的电线"}, "tp -50 -1780 31 135"},
};

constexpr Group kVehicleGroups[] = {
    {{"Cheats: cars", "Чит-меню: машины", "作弊：汽车"}, kRoadCars},
    {{"Cheats: motorcycles", "Чит-меню: мотоциклы", "作弊：摩托车"}, kBikes},
    {{"Cheats: service vehicles", "Чит-меню: машины служб", "作弊：公务车辆"}, kServiceCars},
    {{"Cheats: army and air", "Чит-меню: армия и воздух", "作弊：军用和飞行载具"}, kArmyVehicles},
    {{"Cheats: vehicles by game code", "Чит-меню: машины по кодам игры", "作弊：游戏作弊码载具"}, kCodeVehicles},
};

constexpr Group kPlaceGroups[] = {
    {{"Cheats: the heroes' homes", "Чит-меню: дома героев", "作弊：主角的家"}, kHomes},
    {{"Cheats: places in the city", "Чит-меню: места в городе", "作弊：城里的地点"}, kCityPlaces},
    {{"Cheats: places out of town", "Чит-меню: места за городом", "作弊：城外的地点"}, kFarPlaces},
};

constexpr Group kPeopleGroups[] = {
    {{"Cheats: character, law and army", "Чит-меню: персонаж, закон и армия", "作弊：角色，执法和军队"}, kLawPeople},
    {{"Cheats: character, gangs", "Чит-меню: персонаж, банды", "作弊：角色，帮派"}, kGangPeople},
    {{"Cheats: character, city people", "Чит-меню: персонаж, горожане", "作弊：角色，市民"}, kCityPeople},
    {{"Cheats: character, special", "Чит-меню: персонаж, особые", "作弊：角色，特殊人物"}, kSpecialPeople},
};

}  // namespace gtav::cheats
