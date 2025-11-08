/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include "storage/index/index.h"
// #include "tokenizer/tokenizer.h"
#include "storage/tokenizer/jieba_tokenizer.h" // 引用具体实现
#include "storage/index/bplus_tree.h" // 引用 B+ 树

/**
 * @brief fulltext 全文索引
 * @ingroup Index
 */
class FullTextIndex : public Index
{
public:
  FullTextIndex();
  virtual ~FullTextIndex() noexcept;

  // 匹配基类 Index 的签名
  RC create(Table *table,
            const char *file_name,
            const IndexMeta &index_meta,
            const std::vector<const FieldMeta *> &field_metas) override;
  
  // 匹配基类 Index 的签名
  RC open(Table *table, 
          const char *file_name,
          const IndexMeta &index_meta,
          const std::vector<const FieldMeta *> &field_metas) override;

  RC close();

  RC insert_entry(const char *record, const RID *rid, int &docLength) override;
  RC delete_entry(const char *record, const RID *rid, int &docLength) override;
  RC get_entry(const char *key, int key_len, std::list<RID> &rids) override;
  RC check_unique_conflict(const Record &new_record, const Record &old_record) override;
  IndexScanner *create_scanner(const char *left_key, int left_len, bool left_inclusive, const char *right_key,
      int right_len, bool right_inclusive) override;

  RC sync() override;

  // --- 暴露 B+ 树以供 Scan 算子使用 ---
  BplusTreeHandler& doc_to_len_tree() { return doc_to_len_tree_; }
  BplusTreeHandler& token_to_docs_tree() { return token_to_docs_tree_; }
  BplusTreeHandler& tf_tree() { return tf_tree_; } 
  JiebaTokenizer& tokenizer() { return tokenizer_; }

private:
  bool                       inited_ = false;
  Table                     *table_  = nullptr;
  JiebaTokenizer             tokenizer_;
  BplusTreeHandler           token_to_docs_tree_; // 倒排索引 (Token -> list<RID>)
  BplusTreeHandler           doc_to_len_tree_;    // 文档元数据 (RID -> DocLength)
  BplusTreeHandler           tf_tree_;            // (Token, RID) -> TF
};
