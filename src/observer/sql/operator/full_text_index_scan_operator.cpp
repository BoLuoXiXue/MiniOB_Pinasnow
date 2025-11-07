#include "sql/operator/full_text_index_scan_operator.h"
#include "storage/table/table.h"
#include "storage/db/db.h"
#include <cmath>
#include <set>

FullTextIndexScanOperator::FullTextIndexScanOperator(Table *table, FullTextIndex *index, ReadWriteMode mode,
                                                     unique_ptr<ExprMatchAgainst> match_expr)
    : table_(table), index_(index), mode_(mode), match_expr_(std::move(match_expr))
{}

RC FullTextIndexScanOperator::open(Trx *trx)
{
  if (nullptr == table_ || nullptr == index_) {
    return RC::INTERNAL;
  }
  
  trx_ = trx;
  tuple_.set_schema(table_, table_->table_meta().field_metas());
  
  // 核心逻辑：计算所有文档的 BM25 得分
  RC rc = calculate_bm25_scores();
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to calculate BM25 scores", "rc", strrc(rc));
    return rc;
  }

  // 按得分降序排序
  std::sort(scored_rids_.begin(), scored_rids_.end(), 
      [](const auto& a, const auto& b) {
          // A > B
          return a.second.compare(b.second) > 0;
      });

  result_iterator_ = 0;
  return RC::SUCCESS;
}

RC FullTextIndexScanOperator::calculate_bm25_scores()
{
  // 1. 获取查询字符串并分词
  Value query_val;
  RC rc = match_expr_->query_expr()->try_get_value(query_val);
  if (rc != RC::SUCCESS) {
      LOG_WARN("MATCH...AGAINST query must be a constant string");
      return RC::INVALID_ARGUMENT;
  }
  std::string query_str = query_val.get_string();
  std::vector<std::string> query_tokens;
  
  // 访问索引的分词器 (在 FullTextIndex 中实现)
  // 注意：我们需要修改 FullTextIndex.h，使其 tokenizer_ 可访问
  // 为简单起见，我们在这里 new 一个
  JiebaTokenizer tokenizer;
  rc = tokenizer.cut(query_str, query_tokens);
  if (rc != RC::SUCCESS) return rc;

  // 2. BM25 常量
  const double k1 = 1.5;
  const double b = 0.75;

  // 3. 从 FullTextIndex 获取 B+ 树
  // (这需要 FullTextIndex 暴露其 B+ 树，我们将在 h 文件中添加 getter)
  BplusTreeHandler& doc_tree = index_->doc_to_len_tree();
  BplusTreeHandler& inv_tree = index_->token_to_docs_tree();

  // 4. 从 IndexMeta 获取真实的全局统计数据
  const IndexMeta& index_meta = index_->index_meta();
  const double N = static_cast<double>(index_meta.get_total_doc_count());
  const double avgdl = index_meta.get_avg_doc_length();
  if (N == 0 || avgdl == 0.0) {
    // 如果没有文档或 token，得分为 0
    LOG_TRACE("Empty index statistics, returning empty result.", "N", N, "avgdl", avgdl);
    return RC::SUCCESS; // 返回空结果
    }
  
  // 5. 收集 Posting Lists 并计算 IDF
  std::map<std::string, std::list<RID>> posting_lists;
  std::map<std::string, double> idf;
  std::set<RID, decltype([](const RID& a, const RID& b){ return RID::compare(&a, &b) < 0; })> all_docs;

  for (const std::string& token : query_tokens) {
    if (idf.count(token)) continue; // 跳过重复的查询词

    std::list<RID> doc_list;
    rc = inv_tree.get_entry(token.c_str(), token.length(), doc_list);
    
    double n_q_i = 0.0;
    if (rc == RC::SUCCESS) {
      n_q_i = static_cast<double>(doc_list.size());
      posting_lists[token] = std::move(doc_list);
      for(const auto& rid : posting_lists[token]) {
        all_docs.insert(rid);
      }
    }
    
    // 计算 IDF
    // idf[token] = log( (N - n_q_i + 0.5) / (n_q_i + 0.5) + 1.0 );
    idf[token] = log( (N - n_q_i + 0.5) / (n_q_i + 0.5) );
  }

  // 6. 遍历所有匹配的文档，计算 TF 并累加得分
  std::map<RID, double, decltype([](const RID& a, const RID& b){ return RID::compare(&a, &b) < 0; })> doc_scores;
  
  for (const RID& doc_id : all_docs) {
    // 6a. 获取文档长度 |D|
    std::list<RID> doc_len_rids;
    rc = doc_tree.get_entry(reinterpret_cast<const char*>(&doc_id), sizeof(RID), doc_len_rids);
    if (rc != RC::SUCCESS || doc_len_rids.empty()) {
      LOG_WARN("Could not find doc length for RID", "rid", doc_id.to_string().c_str());
      continue;
    }
    double D = static_cast<double>(doc_len_rids.front().page_num);
    double K = k1 * ((1.0 - b) + b * D / avgdl);
    
    // 6b. 遍历查询词
    for (const std::string& token : query_tokens) {
      // 6c. 计算词频 f(q_i, D)
      double tf = 0.0;
      if (posting_lists.count(token)) {
        tf = static_cast<double>(std::count_if(posting_lists[token].begin(), posting_lists[token].end(), 
            [&doc_id](const RID& rid){ return rid == doc_id; }));
      }
      
      // 6d. 应用 BM25 公式
      if (tf > 0) {
        double score = idf[token] * ( (tf * (k1 + 1.0)) / (tf + K) );
        doc_scores[doc_id] += score;
      }
    }
  }

  // 7. 存储结果
  scored_rids_.clear();
  for (const auto& pair : doc_scores) {
    scored_rids_.emplace_back(pair.first, Value(static_cast<float>(pair.second)));
  }
  
  return RC::SUCCESS;
}


RC FullTextIndexScanOperator::next()
{
  RC rc = RC::SUCCESS;
  bool filter_result = false;
  
  // 遍历预先计算好的 (RID, score) 列表
  while (result_iterator_ < scored_rids_.size()) {
    
    const RID& rid = scored_rids_[result_iterator_].first;
    const Value& score = scored_rids_[result_iterator_].second;
    result_iterator_++;

    // 回表获取记录
    rc = table_->get_record(rid, current_record_);
    if (rc != RC::SUCCESS) {
      LOG_WARN("Failed to get record by RID", "rid", rid.to_string().c_str(), "rc", strrc(rc));
      continue; // 尝试下一条
    }

    // 将 Record 和 Score 放入自定义的 Tuple
    tuple_.set_record_and_score(&current_record_, score);

    // 应用剩余的谓词 (e.g., AND status = 'active')
    rc = filter(tuple_, filter_result);
    if (rc != RC::SUCCESS) {
      return rc;
    }

    if (filter_result) {
      return RC::SUCCESS; // 找到一条匹配的
    }
    // else, continue loop
  }

  return RC::RECORD_EOF;
}

RC FullTextIndexScanOperator::close() {
    scored_rids_.clear();
    return RC::SUCCESS;
}

Tuple *FullTextIndexScanOperator::current_tuple()
{
  return &tuple_;
}

void FullTextIndexScanOperator::set_predicates(vector<unique_ptr<Expression>> &&exprs)
{
  predicates_ = std::move(exprs);
}

// 复制自 TableScanPhysicalOperator::filter
RC FullTextIndexScanOperator::filter(Tuple &tuple, bool &result)
{
  RC    rc = RC::SUCCESS;
  Value value;
  for (unique_ptr<Expression> &expr : predicates_) {
    rc = expr->get_value(tuple, value);
    if (rc != RC::SUCCESS) {
      return rc;
    }

    bool tmp_result = value.get_boolean();
    if (!tmp_result) {
      result = false;
      return rc;
    }
  }

  result = true;
  return rc;
}

string FullTextIndexScanOperator::param() const
{
    return string(index_->index_meta().name()) + " ON " + table_->name();
}