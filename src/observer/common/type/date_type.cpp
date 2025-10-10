#include "common/type/date_type.h"
#include "common/value.h"
#include "common/log/log.h"
#include <ctime>
#include <iomanip>
#include <sstream>
#include <cstdio> // 引入 sscanf

// 内部函数：检查是否为闰年
bool is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

// 内部函数：校验日期的合法性
bool is_valid_date(int year, int month, int day) {
    if (month < 1 || month > 12) {
        return false;
    }
    if (day < 1) {
        return false;
    }

    int days_in_month[] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (is_leap_year(year)) {
        days_in_month[2] = 29;
    }

    if (day > days_in_month[month]) {
        return false;
    }
    return true;
}

// 新的、健壮的日期转天数算法
int32_t date_to_days(int y, int m, int d) {
    if (m < 3) {
        y--;
        m += 12;
    }
    // 此算法计算的是从 0000-03-01 以来的天数
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * m - 457) / 5 + d - 306;
}

// 新的、与上面算法完全对称的天数转日期算法
void days_to_date(int32_t z, int& y, int& m, int& d) {
    z += 306;
    y = (10000 * z + 14780) / 3652425;
    int ddd = z - (365 * y + y / 4 - y / 100 + y / 400);
    if (ddd < 0) {
        y--;
        ddd = z - (365 * y + y / 4 - y / 100 + y / 400);
    }
    int mi = (100 * ddd + 52) / 3060;
    m = (mi + 2) % 12 + 1;
    y = y + (mi + 2) / 12;
    d = ddd - (mi * 306 + 5) / 10 + 1;
}

// ↑↑↑↑↑↑ 核心修改：替换为新的、对称的转换算法 ↑↑↑↑↑↑

int DateType::compare(const Value &left, const Value &right) const
{
  ASSERT(left.attr_type() == AttrType::DATES && right.attr_type() == AttrType::DATES, "invalid type");
  if (left.get_int() < right.get_int()) {
      return -1;
  } else if (left.get_int() > right.get_int()) {
      return 1;
  }
  return 0;
}

RC DateType::set_value_from_str(Value &val, const string &data) const
{
    int year, month, day;

    if (sscanf(data.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
        LOG_WARN("Invalid date format, expect YYYY-MM-DD", "date_string", data.c_str());
        return RC::INVALID_ARGUMENT;
    }

    // 将年份范围限制在 [0, 9999]
    if (year < 0 || year > 9999) {
        LOG_WARN("Invalid year, expected a value between 0 and 3000", "year", year);
        return RC::INVALID_ARGUMENT;
    }

    if (!is_valid_date(year, month, day)) {
        LOG_WARN("Invalid date value", "year", year, "month", month, "day", day);
        return RC::INVALID_ARGUMENT;
    }

    val.set_int(date_to_days(year, month, day), AttrType::DATES);

    return RC::SUCCESS;
}

RC DateType::to_string(const Value &val, string &result) const
{
    int32_t total_days = val.get_int();
    int year, month, day;
    
    days_to_date(total_days, year, month, day);

    std::ostringstream ss;
    ss << std::setfill('0') << std::setw(4) << year << "-"
       << std::setfill('0') << std::setw(2) << month << "-"
       << std::setfill('0') << std::setw(2) << day;
    result = ss.str();
    return RC::SUCCESS;
}