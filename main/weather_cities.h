#pragma once

#include <cstddef>

// IDs are persistent and match miniprogram/utils/weather_cities.js. Append new cities.
inline constexpr const char* weatherCityNames[] = {
  "本地", "北京", "上海", "广州", "深圳",
  "杭州", "成都", "武汉", "香港",
  "南京", "无锡", "徐州", "常州", "苏州", "南通",
  "连云港", "淮安", "盐城", "扬州", "镇江", "泰州", "宿迁",
  "合肥", "芜湖", "蚌埠", "淮南", "马鞍山", "淮北",
  "铜陵", "安庆", "黄山", "滁州", "阜阳", "宿州",
  "六安", "亳州", "池州", "宣城",
};
inline constexpr std::size_t weatherCityCount = sizeof(weatherCityNames) / sizeof(*weatherCityNames);
