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

// 为了跨平台和避免2038问题，我们将日期转换为从公元0年1月1日开始的天数
// 注意：这是一个简化的儒略日计数，仅用于内部存储和比较
int32_t date_to_days(int year, int month, int day) {
    if (month < 3) {
        year--;
        month += 12;
    }
    return 365 * year + year / 4 - year / 100 + year / 400 + (153 * month - 457) / 5 + day - 306;
}

void days_to_date(int32_t total_days, int& year, int& month, int& day) {
    int a = total_days + 306;
    int b = (4 * a + 3) / 146097;
    int c = a - (146097 * b) / 4;
    int d = (4 * c + 3) / 1461;
    int e = c - (1461 * d) / 4;
    int m = (5 * e + 2) / 153;
    day = e - (153 * m + 2) / 5;
    month = m < 10 ? m + 3 : m - 9;
    year = b * 100 + d + (month <= 2);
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

    // 使用 sscanf 来灵活解析 YYYY-M-D, YYYY-MM-DD 等格式
    // 它会读取三个整数，并确保它们之间是用 '-' 分隔的
    if (sscanf(data.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
        LOG_WARN("Invalid date format, expect YYYY-MM-DD", "date_string", data.c_str());
        return RC::INVALID_ARGUMENT;
    }
    
    if (year < 0 || year > 9999) {
        LOG_WARN("Invalid year format, a four-digit year is expected", "year", year);
        return RC::INVALID_ARGUMENT;
    }

    if (!is_valid_date(year, month, day)) {
        LOG_WARN("Invalid date value", "year", year, "month", month, "day", day);
        return RC::INVALID_ARGUMENT;
    }

    // 内部使用一个整数存储从某个基准日期开始的天数，以避免2038问题
    val.set_int(date_to_days(year, month, day), AttrType::DATES);

    return RC::SUCCESS;
}

RC DateType::to_string(const Value &val, string &result) const
{
    int32_t total_days = val.get_int();
    int year, month, day;
    
    days_to_date(total_days, year, month, day);

    std::ostringstream ss;
    // 输出时统一格式化为两位日月
    ss << std::setfill('0') << std::setw(4) << year << "-"
       << std::setfill('0') << std::setw(2) << month << "-"
       << std::setfill('0') << std::setw(2) << day;
    result = ss.str();
    return RC::SUCCESS;
}