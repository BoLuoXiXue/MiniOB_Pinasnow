/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "storage/index/full_text_index.h"
#include "storage/table/table.h"
#include "storage/db/db.h"
#include "common/log/log.h"
#include "common/lang/bitmap.h"
#include "storage/record/record.h"
#include "storage/record/lob_handler.h" // 包含 LOB Handler
#include "common/type/lob_ref.h"     // 包含 LobRef 定义
#include <map>
#include <cstring>

// 构造函数：初始化分词器
FullTextIndex::FullTextIndex()
{
    // tokenizer_ 成员变量 在构造时
    // 会自动调用 cppjieba::Jieba 的默认构造函数，
    // 该构造函数负责加载 /usr/local/dict/ 下的词典。
}

FullTextIndex::~FullTextIndex() noexcept
{
    close();
}

RC FullTextIndex::close()
{
    if (inited_) {
        token_to_docs_tree_.close();
        doc_to_len_tree_.close();
        tf_tree_.close();
        inited_ = false;
        LOG_INFO("FullTextIndex closed", "index", index_meta_.name());
    }
    return RC::SUCCESS;
}

RC FullTextIndex::create(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas)
{
    if (inited_) {
        LOG_WARN("FullTextIndex already inited", "index", index_meta.name());
        return RC::RECORD_OPENNED;
    }

    RC rc = Index::init(index_meta, field_metas);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to init Index base", "index", index_meta.name());
        return rc;
    }

    // 全文索引仅支持单列
    if (field_metas.size() != 1) {
        LOG_WARN("FullTextIndex only supports single column", "index", index_meta.name());
        return RC::INVALID_ARGUMENT;
    }

    // 检查解析器
    if (index_meta.parser_name() != "jieba") {
        LOG_WARN("FullTextIndex only supports 'jieba' parser", "parser", index_meta.parser_name().c_str());
        return RC::INVALID_ARGUMENT;
    }
    
    table_ = table;
    BufferPoolManager &bpm = table->db()->buffer_pool_manager();
    LogHandler &log_handler = table->db()->log_handler();

    // 1. 创建倒排索引 (Token -> list<RID>)
    const int32_t MAX_TOKEN_LENGTH = 100; 
    std::string inv_file = std::string(file_name) + ".idx_inv";
    rc = token_to_docs_tree_.create(log_handler, bpm, inv_file.c_str(), 
                                    AttrType::CHARS, MAX_TOKEN_LENGTH);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to create inverted index btree", "file", inv_file.c_str(), "rc", strrc(rc));
        return rc;
    }

    // 2. 创建文档元数据索引 (RID -> DocLength)
    std::string doc_file = std::string(file_name) + ".idx_doc";
    std::vector<AttrType> key_types = {AttrType::INTS, AttrType::INTS};
    std::vector<int32_t> key_lengths = {sizeof(PageNum), sizeof(SlotNum)};
    
    rc = doc_to_len_tree_.create(log_handler, bpm, doc_file.c_str(),
                                 key_types, key_lengths);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to create doc metadata index btree", "file", doc_file.c_str(), "rc", strrc(rc));
        token_to_docs_tree_.close();
        return rc;
    }

    // 3. 创建 TF 索引 ((Token, RID) -> TF)
    std::string tf_file = std::string(file_name) + ".idx_tf";
    // Key 是 (Token, RID)
    std::vector<AttrType> tf_key_types = {AttrType::CHARS, AttrType::INTS, AttrType::INTS};
    std::vector<int32_t> tf_key_lengths = {MAX_TOKEN_LENGTH, sizeof(PageNum), sizeof(SlotNum)};
    
    rc = tf_tree_.create(log_handler, bpm, tf_file.c_str(),
                         tf_key_types, tf_key_lengths);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to create tf index btree", "file", tf_file.c_str(), "rc", strrc(rc));
        token_to_docs_tree_.close();
        doc_to_len_tree_.close();
        return rc;
    }

    inited_ = true;
    LOG_INFO("FullTextIndex created successfully", "index", index_meta.name());
    return RC::SUCCESS;
}

RC FullTextIndex::open(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas)
{
    if (inited_) {
        LOG_WARN("FullTextIndex already inited", "index", index_meta.name());
        return RC::RECORD_OPENNED;
    }

    RC rc = Index::init(index_meta, field_metas);
    if (rc != RC::SUCCESS) { return rc; }
    
    table_ = table;
    BufferPoolManager &bpm = table->db()->buffer_pool_manager();
    LogHandler &log_handler = table->db()->log_handler();

    // 1. 打开倒排索引
    std::string inv_file = std::string(file_name) + ".idx_inv";
    rc = token_to_docs_tree_.open(log_handler, bpm, inv_file.c_str());
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to open inverted index btree", "file", inv_file.c_str(), "rc", strrc(rc));
        return rc;
    }

    // 2. 打开文档元数据索引
    std::string doc_file = std::string(file_name) + ".idx_doc";
    rc = doc_to_len_tree_.open(log_handler, bpm, doc_file.c_str());
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to open doc metadata index btree", "file", doc_file.c_str(), "rc", strrc(rc));
        token_to_docs_tree_.close();
        return rc;
    }

    // 3. 打开 TF 索引
    std::string tf_file = std::string(file_name) + ".idx_tf";
    rc = tf_tree_.open(log_handler, bpm, tf_file.c_str());
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to open tf index btree", "file", tf_file.c_str(), "rc", strrc(rc));
        token_to_docs_tree_.close();
        doc_to_len_tree_.close();
        return rc;
    }

    inited_ = true;
    LOG_INFO("FullTextIndex opened successfully", "index", index_meta.name());
    return RC::SUCCESS;
}

// 这是索引回填（Backfill）和 INSERT 的核心
RC FullTextIndex::insert_entry(const char *record_data, const RID *rid, int &docLength)
{
    docLength = 0;

    if (!inited_) {
        return RC::FILE_NOT_OPENED;
    }

    const FieldMeta *field = field_metas_[0];
    const TableMeta &table_meta = table_->table_meta();

    // 1. 检查 NULL
    int user_field_num = table_meta.field_num() - table_meta.sys_field_num();
    common::Bitmap null_bitmap(const_cast<char *>(record_data), user_field_num);
    
    if (field->nullable() && null_bitmap.get_bit(field->field_id())) {
        // 字段为 NULL，不索引
        return RC::SUCCESS;
    }

    // 2. 提取文本数据
    const char *data_ptr = record_data + field->offset();
    std::string text_to_index;
    RC rc = RC::SUCCESS;

    // --- LOB 处理 ---
    if (field->type() == AttrType::TEXTS) {
        LobFileHandler *lob_handler = table_->lob_handler();
        if (lob_handler == nullptr) {
            LOG_WARN("LOB handler is null, cannot index TEXT column.");
            return RC::INTERNAL;
        }
        const LobRef &lob_ref = *reinterpret_cast<const LobRef *>(data_ptr);
        
        if (lob_ref_valid(lob_ref) && lob_ref.length > 0) {
            std::vector<char> lob_buffer(lob_ref.length);
            rc = lob_handler->get_data(lob_ref.offset, lob_ref.length, lob_buffer.data());
            if (rc != RC::SUCCESS) {
                LOG_WARN("Failed to read LOB data for full-text indexing", "rc", strrc(rc));
                return rc;
            }
            text_to_index.assign(lob_buffer.data(), lob_buffer.size());
        }
        // else, text_to_index 保持为空, docLength 将为 0
    } 
    // --- LOB 处理结束 ---
    else if (field->type() == AttrType::CHARS) {
        text_to_index = std::string(data_ptr, field->len());
        // trim trailing spaces or nulls
        text_to_index.assign(text_to_index.c_str());
    } else {
        // 不支持的类型
        return RC::SUCCESS;
    }

    // 3. 使用 Jieba 分词
    std::vector<std::string> tokens;
    rc = tokenizer_.cut(text_to_index, tokens);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Jieba cut failed", "rc", strrc(rc));
        return rc;
    }

    // 3a. 计算 TF (Term Frequency)
    const int32_t MAX_TOKEN_LENGTH = 100;
    std::map<std::string, int> tf_counts;
    for (const std::string &token : tokens) {
        if (token.length() <= MAX_TOKEN_LENGTH) {
            tf_counts[token]++;
        }
    }

    // 4. 存储文档长度 (DocLength)
    // BplusTreeHandler::insert_entry 内部会创建 BplusTreeMiniTransaction，
    // 确保此操作被写入 WAL。
    docLength = static_cast<int>(tokens.size()); // **设置 out-param**

    // 滥用 RID 结构来存储 DocLength
    RID fake_rid_with_doclen(docLength, 0);

    rc = doc_to_len_tree_.insert_entry(reinterpret_cast<const char *>(rid), &fake_rid_with_doclen);
    if (rc != RC::SUCCESS && rc != RC::RECORD_DUPLICATE_KEY) {
        LOG_WARN("Failed to insert doc length", "rc", strrc(rc));
        return rc;
    }

    // 5. 存储倒排索引 (Token -> RID)
    char token_buffer[MAX_TOKEN_LENGTH]; // 创建固定长度的缓冲区
    char tf_key_buffer[MAX_TOKEN_LENGTH + sizeof(RID)]; // (token, rid) 复合键
    // 遍历 tf_counts map，而不是 tokens vector
    for (const auto& pair : tf_counts) {
        const std::string& token = pair.first;
        int tf_count = pair.second;

        // 5a. 存储倒排索引 (Token -> RID)
        // Key 是 token, Value 是 rid
        memset(token_buffer, 0, MAX_TOKEN_LENGTH);
        memcpy(token_buffer, token.c_str(), token.length());
        rc = token_to_docs_tree_.insert_entry(token_buffer, rid);
        
        if (rc != RC::SUCCESS && rc != RC::RECORD_DUPLICATE_KEY) {
            LOG_WARN("Failed to insert token to inverted index", "token", token.c_str(), "rc", strrc(rc));
        }

        // 5b. 存储 TF 索引 ((Token, RID) -> TF)
        // Key 是 (token, rid) 复合键
        memset(tf_key_buffer, 0, sizeof(tf_key_buffer));
        memcpy(tf_key_buffer, token.c_str(), token.length()); // Key part 1: token
        memcpy(tf_key_buffer + MAX_TOKEN_LENGTH, rid, sizeof(RID)); // Key part 2: rid
        
        // Value 是 TF
        RID fake_rid_with_tf(tf_count, 0);
        
        // BplusTreeHandler::insert_entry 内部会用 (tf_key_buffer, &fake_rid_with_tf) 
        // 构造一个 *新* 的复合键，但因为 tf_key_buffer 已经唯一，
        // 并且 B+ 树的值槽是 RID 大小，所以这能正确存入 TF。
        rc = tf_tree_.insert_entry(tf_key_buffer, &fake_rid_with_tf);

        if (rc != RC::SUCCESS && rc != RC::RECORD_DUPLICATE_KEY) {
            LOG_WARN("Failed to insert token to tf index", "token", token.c_str(), "rc", strrc(rc));
        }
    }

    return RC::SUCCESS;
}

RC FullTextIndex::delete_entry(const char *record_data, const RID *rid, int &docLength)
{
    docLength = 0; // 默认
    if (!inited_) {
        return RC::FILE_NOT_OPENED;
    }

    const FieldMeta *field = field_metas_[0];
    const TableMeta &table_meta = table_->table_meta();

    // 1. 检查 NULL
    int user_field_num = table_meta.field_num() - table_meta.sys_field_num();
    common::Bitmap null_bitmap(const_cast<char *>(record_data), user_field_num);
    
    if (field->nullable() && null_bitmap.get_bit(field->field_id())) {
        return RC::SUCCESS;
    }

    // 2. 提取文本数据
    const char *data_ptr = record_data + field->offset();
    std::string text_to_index;
    RC rc = RC::SUCCESS;

    // --- LOB 处理 ---
    if (field->type() == AttrType::TEXTS) {
        LobFileHandler *lob_handler = table_->lob_handler();
        if (lob_handler == nullptr) {
            LOG_WARN("LOB handler is null, cannot delete index entries for TEXT column.");
            return RC::INTERNAL;
        }
        const LobRef &lob_ref = *reinterpret_cast<const LobRef *>(data_ptr);
        
        if (lob_ref_valid(lob_ref) && lob_ref.length > 0) {
            std::vector<char> lob_buffer(lob_ref.length);
            rc = lob_handler->get_data(lob_ref.offset, lob_ref.length, lob_buffer.data());
            if (rc != RC::SUCCESS) {
                LOG_WARN("Failed to read LOB data for full-text delete", "rc", strrc(rc));
                return rc; // 无法获取 LOB，无法分词，无法删除
            }
            text_to_index.assign(lob_buffer.data(), lob_buffer.size());
        }
    } 
    // --- LOB 处理结束 ---
    else if (field->type() == AttrType::CHARS) {
        text_to_index = std::string(data_ptr, field->len());
        text_to_index.assign(text_to_index.c_str());
    } else {
        return RC::SUCCESS;
    }

    // 3. 使用 Jieba 分词
    std::vector<std::string> tokens;
    rc = tokenizer_.cut(text_to_index, tokens);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Jieba cut failed during delete", "rc", strrc(rc));
        return rc;
    }

    // 3a. 获取唯一 Tokens
    const int32_t MAX_TOKEN_LENGTH = 100;
    std::set<std::string> unique_tokens;
    for (const std::string &token : tokens) {
        if (token.length() <= MAX_TOKEN_LENGTH) {
            unique_tokens.insert(token);
        }
    }

    docLength = static_cast<int>(tokens.size()); // **设置 out-param**

    // 4. 删除文档长度 (DocLength)
    // BplusTreeHandler::delete_entry 内部会创建 BplusTreeMiniTransaction，
    // 确保此操作被写入 WAL。
    
    // 我们需要先 Get 才能 Delete，因为 B+ 树的 delete_entry 需要完整的 (Key, Value) 对。
    // 这在并发场景下不是最优的，但对于 WAL 是必需的。
    std::list<RID> found_rids;
    rc = doc_to_len_tree_.get_entry(reinterpret_cast<const char *>(rid), sizeof(RID), found_rids);
    
    if (rc == RC::SUCCESS && !found_rids.empty()) {
        const RID& fake_rid_with_doclen = found_rids.front();
        rc = doc_to_len_tree_.delete_entry(reinterpret_cast<const char *>(rid), &fake_rid_with_doclen);
        if (rc != RC::SUCCESS && rc != RC::RECORD_NOT_EXIST) {
            LOG_WARN("Failed to delete doc length", "rc", strrc(rc));
        }
    } else if (rc != RC::RECORD_NOT_EXIST) {
        LOG_WARN("Failed to get doc length for delete", "rc", strrc(rc));
    }

    // 5. 删除倒排索引 (Token -> RID)
    char token_buffer[MAX_TOKEN_LENGTH];
    char tf_key_buffer[MAX_TOKEN_LENGTH + sizeof(RID)]; // (token, rid) 复合键
    // 遍历 unique_tokens set，而不是 tokens vector
    for (const std::string &token : unique_tokens) {
        // 5a. 删除倒排索引 (Token -> RID)
        memset(token_buffer, 0, MAX_TOKEN_LENGTH);
        memcpy(token_buffer, token.c_str(), token.length());
        rc = token_to_docs_tree_.delete_entry(token_buffer, rid);
        
        if (rc != RC::SUCCESS && rc != RC::RECORD_NOT_EXIST) {
            LOG_WARN("Failed to delete token from inverted index", "token", token.c_str(), "rc", strrc(rc));
        }

        // 5b. 删除 TF 索引 ((Token, RID) -> TF)
        // Key 是 (token, rid) 复合键
        memset(tf_key_buffer, 0, sizeof(tf_key_buffer));
        memcpy(tf_key_buffer, token.c_str(), token.length());
        memcpy(tf_key_buffer + MAX_TOKEN_LENGTH, rid, sizeof(RID));

        // B+ 树的 delete_entry 需要 (Key, Value) 对
        // 我们必须先 Get 才能 Delete
        std::list<RID> found_tfs;
        rc = tf_tree_.get_entry(tf_key_buffer, sizeof(tf_key_buffer), found_tfs);

        if (rc == RC::SUCCESS && !found_tfs.empty()) {
            rc = tf_tree_.delete_entry(tf_key_buffer, &found_tfs.front());
            if (rc != RC::SUCCESS && rc != RC::RECORD_NOT_EXIST) {
                LOG_WARN("Failed to delete token from tf index", "token", token.c_str(), "rc", strrc(rc));
            }
        } else if (rc != RC::RECORD_NOT_EXIST) {
            LOG_WARN("Failed to get tf for delete", "token", token.c_str(), "rc", strrc(rc));
        }
    }

    return RC::SUCCESS;
}

RC FullTextIndex::sync()
{
    RC rc = token_to_docs_tree_.sync();
    if (rc != RC::SUCCESS) return rc;
    rc = doc_to_len_tree_.sync();
    rc = tf_tree_.sync();
    return rc;
}

// BplusTreeIndex 的其余方法对 FullTextIndex 没有意义
RC FullTextIndex::get_entry(const char *key, int key_len, std::list<RID> &rids) 
{ 
    return RC::UNIMPLEMENTED; 
}

RC FullTextIndex::check_unique_conflict(const Record &new_record, const Record &old_record)
{
    // 全文索引不强制唯一性
    return RC::SUCCESS;
}

IndexScanner *FullTextIndex::create_scanner(const char *left_key, int left_len, bool left_inclusive, const char *right_key,
    int right_len, bool right_inclusive)
{
    // 扫描将在阶段 4 (MATCH...AGAINST) 中实现
    return nullptr;
}