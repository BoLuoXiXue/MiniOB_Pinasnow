#include "sql/expr/expr_tokenize.h"
#include "common/log/log.h"

RC ExprTokenize::do_tokenize(const Value &text_val, const Value &parser_val, Value &result) const
{
  RC rc = RC::SUCCESS;
  // 1. 检查参数是否为 NULL
  if (text_val.is_null() || parser_val.is_null()) {
    result.set_null();
    return RC::SUCCESS;
  }

  // 2. 检查分词器名称
  string parser_name = parser_val.get_string();
  if (strcasecmp(parser_name.c_str(), "jieba") != 0) {
    LOG_WARN("unsupported tokenizer name. only 'jieba' is supported. got=%s", parser_name.c_str());
    return RC::INVALID_ARGUMENT;
  }

  // 3. 获取待分词文本
  string text = text_val.get_string();
  if (text.empty()) {
    result.set_string("[]", 2); // 返回空数组
    return RC::SUCCESS;
  }

  // 4. 执行分词
  JiebaTokenizer tokenizer; // 默认构造函数将加载词典
  std::vector<std::string> tokens;
  rc = tokenizer.cut(text, tokens); // cut 方法内部会移除停用词
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to cut text using jieba tokenizer. rc=%s", strrc(rc));
    return rc;
  }

  // 5. 格式化为 JSON 数组风格的字符串
  stringstream ss;
  ss << "[";
  for (size_t i = 0; i < tokens.size(); ++i) {
    if (i > 0) {
      ss << ", ";
    }
    // 为每个 token 加上双引号
    ss << "\"" << tokens[i] << "\"";
  }
  ss << "]";

  string result_str = ss.str();
  result.set_string(result_str.c_str(), result_str.length());
  return RC::SUCCESS;
}

RC ExprTokenize::get_value(const Tuple &tuple, Value &value) const
{
  Value text_val;
  Value parser_val;
  RC    rc = RC::SUCCESS;

  rc = text_expr_->get_value(tuple, text_val);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of text expression. rc=%s", strrc(rc));
    return rc;
  }

  rc = parser_expr_->get_value(tuple, parser_val);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of parser expression. rc=%s", strrc(rc));
    return rc;
  }

  return do_tokenize(text_val, parser_val, value);
}

RC ExprTokenize::try_get_value(Value &value) const
{
  Value text_val;
  Value parser_val;
  RC    rc = RC::SUCCESS;

  rc = text_expr_->try_get_value(text_val);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to try get value of text expression. rc=%s", strrc(rc));
    return rc;
  }

  rc = parser_expr_->try_get_value(parser_val);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to try get value of parser expression. rc=%s", strrc(rc));
    return rc;
  }

  return do_tokenize(text_val, parser_val, value);
}