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
    // 允许年份为0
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

// 最终版：精确的日期转天数算法 (格里高利历 -> 儒略日数)
int32_t date_to_days(int year, int month, int day) {
    int a = (14 - month) / 12;
    int y = year + 4800 - a;
    int m = month + 12 * a - 3;
    return day + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
}

// 最终版：与上面算法完全对称的天数转日期算法 (儒略日数 -> 格里高利历)
void days_to_date(int32_t jdn, int& year, int& month, int& day) {
    int a = jdn + 32044;
    int b = (4 * a + 3) / 146097;
    int c = a - (146097 * b) / 4;
    int d = (4 * c + 3) / 1461;
    int e = c - (1461 * d) / 4;
    int m = (5 * e + 2) / 153;
    day = e - (153 * m + 2) / 5 + 1;
    month = m + 3 - 12 * (m / 10);
    year = 100 * b + d - 4800 + (m / 10);
}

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

    // 年份范围检查为 [0, 9999]
    if (year < 0 || year > 9999) {
        // LOG_WARN("Invalid year, expected a value between 0 and 9999", "year", year);
        return RC::INVALID_ARGUMENT;
    }

    if (!is_valid_date(year, month, day)) {
        // LOG_WARN("Invalid date value", "year", year, "month", "day", day);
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