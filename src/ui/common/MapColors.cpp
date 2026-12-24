#include "ui/common/MapColors.h"

namespace p1::ui {
MapColors mapColors(bool dark) {
    return dark ? MapColors{"#242729","#596065","#353B3F","#737B80","#D4D9DD","#67A9FF","#90DBB8","#303234","#293D32","#263F50","#42464A","#51575C",QColor("#9CCBEA"),QColor(36,39,41,220),QColor("#B09CDE"),QColor("#D7CAFC"),QColor("#FF8FB1"),QColor("#AFC5FF"),{"#C0C4C8","#A9ADB1","#92969A","#7C8084","#676B6F","#52565A","#3F4346"},{"#292C2F","#292C2F","#292C2F","#292C2F","#292C2F","#292C2F","#292C2F"},QColor("#C16A1A"),QColor("#737B83"),QColor("#292C2F"),QColor("#4A5056"),QColor("#7F868D"),QColor("#2A2E32")}
                : MapColors{"#F2F3F4","#FFFFFF","#D2D5D8","#E1E4E7","#5C636A","#2879E8","#21684F","#ECEAE5","#DAE8D2","#BBDCEB","#E0DDD8","#C8C5C0",QColor("#2A5B7C"),QColor(242,243,244,220),QColor("#4335BC"),QColor("#2E228E"),QColor("#D6336C"),QColor("#2348DC"),{"#83878A","#95999D","#A8ACB0","#BABFC3","#CED2D6","#FFFFFF","#E3E6EA"},{"#6F7276","#808488","#92969A","#A2A6AA","#B2B6BA","#D2D5D8","#CBCFD4"},QColor("#C16A1A"),QColor("#B1B9C3"),QColor("#9FA8B4"),QColor("#D5D9DF"),QColor("#858C95"),QColor("#FFFFFF")};
}
}
