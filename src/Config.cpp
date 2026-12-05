#include "Config.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cmath>
static float Number(const nlohmann::json& j, const char* key, float fallback, float lo, float hi) {
    float v = j.value(key, fallback);
    if (!std::isfinite(v) || v < lo || v > hi) throw std::runtime_error(std::string("Out of range: ") + key);
    return v;
}
static D2D1_COLOR_F Color(const std::string& s, float alpha) {
    if (s.size()!=7 || s[0]!='#' || s.find_first_not_of("0123456789aAbBcCdDeEfF",1)!=std::string::npos)
        throw std::runtime_error("Colors must be #RRGGBB");
    auto v=std::stoul(s.substr(1),nullptr,16);
    return {float((v>>16)&255)/255, float((v>>8)&255)/255, float(v&255)/255, alpha};
}
Config Config::Load(const fs::path& path) {
    std::ifstream f(path); if (!f) throw std::runtime_error("Cannot open config.json beside executable");
    auto j=nlohmann::json::parse(f); if (!j.is_object()) throw std::runtime_error("Config must be an object");
    Config c;
    c.wallpaper=Wide(j.value("wallpaper",std::string{}));
    if (!c.wallpaper.empty()) {
        if (c.wallpaper.is_relative()) c.wallpaper=path.parent_path()/c.wallpaper;
        c.wallpaper=fs::absolute(c.wallpaper).lexically_normal();
        if (!fs::is_regular_file(c.wallpaper)) throw std::runtime_error("Wallpaper must be an existing local file");
    }
    c.font=Wide(j.value("font",std::string("Segoe UI")));
    c.dateFormat=Wide(j.value("dateFormat",std::string("dddd, d MMMM yyyy")));
    c.fontSize=Number(j,"fontSize",72,8,512); c.dateSize=Number(j,"dateSize",24,8,256);
    c.x=Number(j,"x",64,0,32768); c.y=Number(j,"y",64,0,32768);
    c.shadowOffset=Number(j,"shadowOffset",3,0,32);
    c.color=Color(j.value("color",std::string("#FFFFFF")),1);
    c.shadowColor=Color(j.value("shadowColor",std::string("#000000")),Number(j,"shadowOpacity",0.65f,0,1));
    c.use24Hour=j.value("use24Hour",true); c.showSeconds=j.value("showSeconds",true);
    c.centeredClock=j.value("centeredClock",false);
    c.weekdayFont=Wide(j.value("weekdayFont",std::string("Anurati")));
    c.weekdaySize=Number(j,"weekdaySize",80,8,512);
    c.clockXPercent=Number(j,"clockXPercent",50,0,100);
    c.clockYPercent=Number(j,"clockYPercent",50,0,100);
    return c;
}
