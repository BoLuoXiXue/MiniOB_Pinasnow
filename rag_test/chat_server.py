from flask import Flask, jsonify, request
from flask_cors import CORS
import os
import logging
from datetime import datetime
from pathlib import Path

app = Flask(__name__)
CORS(app)

# 配置日志
logging.basicConfig(
    level=logging.INFO,
    format='%(asctime)s - %(name)s - %(levelname)s - %(message)s'
)
logger = logging.getLogger(__name__)

# 工作目录
WORK_DIR = Path(__file__).parent
ANSWER_FILE = WORK_DIR / "answers.txt"

# 根据 vector_type_implementation_guide.md 生成的问题列表
QUESTIONS = [
    "MiniOB 中 VECTOR 类型的默认维度和最大维度分别是多少？",
    "如何在 MiniOB 中创建一个包含向量列的表？请给出 SQL 示例。",
    "VECTOR 类型支持哪些比较操作？有什么限制？",
    "DISTANCE 函数支持哪些距离度量方式？它们的计算公式是什么？",
    "STRING_TO_VECTOR 函数的同义词是什么？它接受什么格式的字符串？",
    "VECTOR_TO_STRING 函数的输出格式是什么？最大输出大小是多少字节？",
    "在 MiniOB 中如何插入向量类型的数据？请给出完整的 INSERT 语句示例。",
    "向量数据在记录中的存储格式是怎样的？包含哪些部分？",
    "实现向量类型需要修改哪些核心文件？请列出主要的新增文件和需要修改的文件。",
    "在查询向量列时，MiniOB 会自动做什么处理？为什么要这样处理？"
]

# 问题索引和答案存储
current_question_index = 0
answers = []


@app.route('/get_question', methods=['GET'])
def get_question():
    """获取当前问题"""
    global current_question_index
    
    if current_question_index >= len(QUESTIONS):
        logger.info("所有问题已发送完毕")
        # 返回一个明确的完成消息而不是 None
        return jsonify({
            "question": "所有问题已完成，感谢您的回答！",
            "completed": True,
            "message": "所有问题已完成",
            "total": len(QUESTIONS),
            "answered": len(answers)
        }), 200
    
    question = QUESTIONS[current_question_index]
    logger.info(f"发送问题 {current_question_index + 1}/{len(QUESTIONS)}: {question}")
    
    return jsonify({
        "question": question,
        "completed": False,
        "index": current_question_index + 1,
        "total": len(QUESTIONS)
    }), 200


@app.route('/post_answer', methods=['POST'])
def post_answer():
    """接收答案并保存"""
    global current_question_index, answers
    
    try:
        data = request.get_json()
        if not data or 'answer' not in data:
            return jsonify({"error": "缺少 answer 字段"}), 400
        
        answer = data['answer']
        
        # 记录问答对
        qa_pair = {
            "question_index": current_question_index + 1,
            "question": QUESTIONS[current_question_index] if current_question_index < len(QUESTIONS) else "未知",
            "answer": answer,
            "timestamp": datetime.now().isoformat()
        }
        answers.append(qa_pair)
        
        logger.info(f"收到答案 {current_question_index + 1}/{len(QUESTIONS)}")
        logger.info(f"答案内容: {answer[:100]}..." if len(answer) > 100 else f"答案内容: {answer}")
        
        # 保存到文件
        save_answer_to_file(qa_pair)
        
        # 移动到下一个问题
        current_question_index += 1
        
        return jsonify({
            "status": "success",
            "message": "答案已保存",
            "next_question_index": current_question_index + 1 if current_question_index < len(QUESTIONS) else None,
            "total_questions": len(QUESTIONS),
            "answered": len(answers)
        }), 200
        
    except Exception as e:
        logger.error(f"保存答案时出错: {str(e)}")
        return jsonify({"error": str(e)}), 500


def save_answer_to_file(qa_pair):
    """将问答对保存到文件"""
    try:
        # 确保目录存在
        ANSWER_FILE.parent.mkdir(parents=True, exist_ok=True)
        
        # 追加模式写入文件
        with open(ANSWER_FILE, 'a', encoding='utf-8') as f:
            f.write("=" * 80 + "\n")
            f.write(f"问题 {qa_pair['question_index']}/{len(QUESTIONS)}\n")
            f.write(f"时间: {qa_pair['timestamp']}\n")
            f.write("-" * 80 + "\n")
            f.write(f"Q: {qa_pair['question']}\n")
            f.write("-" * 80 + "\n")
            f.write(f"A: {qa_pair['answer']}\n")
            f.write("=" * 80 + "\n\n")
        
        logger.info(f"答案已保存到: {ANSWER_FILE}")
        
    except Exception as e:
        logger.error(f"写入文件失败: {str(e)}")
        raise


@app.route('/status', methods=['GET'])
def get_status():
    """获取当前状态"""
    return jsonify({
        "total_questions": len(QUESTIONS),
        "current_index": current_question_index,
        "answered": len(answers),
        "remaining": len(QUESTIONS) - current_question_index,
        "answer_file": str(ANSWER_FILE),
        "file_exists": ANSWER_FILE.exists()
    }), 200


@app.route('/reset', methods=['POST'])
def reset():
    """重置问答状态"""
    global current_question_index, answers
    
    current_question_index = 0
    answers = []
    
    # 备份旧的答案文件
    if ANSWER_FILE.exists():
        backup_file = ANSWER_FILE.with_suffix(f'.backup_{datetime.now().strftime("%Y%m%d_%H%M%S")}.txt')
        ANSWER_FILE.rename(backup_file)
        logger.info(f"旧答案文件已备份至: {backup_file}")
    
    logger.info("问答状态已重置")
    
    return jsonify({
        "status": "success",
        "message": "状态已重置"
    }), 200


@app.route('/', methods=['GET'])
def index():
    """首页"""
    return jsonify({
        "service": "MiniOB RAG Chat Server",
        "version": "1.0.0",
        "endpoints": {
            "get_question": "/get_question (GET)",
            "post_answer": "/post_answer (POST)",
            "status": "/status (GET)",
            "reset": "/reset (POST)"
        },
        "description": "用于与 RAG 工作流中的 Chat Input 和 Test Output 组件交互"
    }), 200


if __name__ == '__main__':
    logger.info("=" * 80)
    logger.info("MiniOB RAG Chat Server 启动")
    logger.info(f"工作目录: {WORK_DIR}")
    logger.info(f"答案文件: {ANSWER_FILE}")
    logger.info(f"问题总数: {len(QUESTIONS)}")
    logger.info("=" * 80)
    
    # 创建答案文件并写入标题
    if not ANSWER_FILE.exists():
        with open(ANSWER_FILE, 'w', encoding='utf-8') as f:
            f.write("MiniOB 向量类型实现问答记录\n")
            f.write(f"生成时间: {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}\n")
            f.write(f"问题总数: {len(QUESTIONS)}\n")
            f.write("=" * 80 + "\n\n")
    
    # 启动服务器
    app.run(
        host='0.0.0.0',
        port=8000,
        debug=True
    )