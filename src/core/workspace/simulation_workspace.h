#ifndef ROBOT_REPLAY_CORE_WORKSPACE_SIMULATION_WORKSPACE_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_SIMULATION_WORKSPACE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/model/snapshot.h"
#include "core/workspace/workspace_config_schema.h"

namespace robot_replay {

// 仿真投喂模式常量（对应 config.json 中 simulation.feed_mode 字段）
inline constexpr const char* FEED_MODE_FOLLOW_PLAYBACK = "Follow Playback";
inline constexpr const char* FEED_MODE_FIXED_SPEED = "Fixed Speed";

// 仿真运行上下文：
// - Subscribe* 系列接口用于接收来自文件解析器的原始有序输入流（与快照直落相互独立）；
// - Publish 系列接口用于将仿真计算或加工后的结果发布到快照中心（不会再回流广播给其他实例）；
// - Config() / GetBoolParam() 用于读取当前工作区绑定的独立参数配置文件（config.json）。
class SimulationContext {
public:
    using RecordHandler = std::function<void(const DataRecord&)>;
    using PublishSink = std::function<void(DataRecord)>;

    SimulationContext(JsonValue workspace_config, PublishSink publish_sink)
        : config_(std::move(workspace_config)), publish_sink_(std::move(publish_sink)) {}

    // 按精确 (DataType, topic) 订阅解析器原始输入
    void Subscribe(DataType data_type, const std::string& topic, RecordHandler handler) {
        if (!handler) {
            return;
        }
        exact_handlers_[{data_type, topic}].push_back(std::move(handler));
    }

    // 按数据类型订阅该类型的全部解析器原始输入（不限 Topic）
    void SubscribeByType(DataType data_type, RecordHandler handler) {
        if (!handler) {
            return;
        }
        type_handlers_[data_type].push_back(std::move(handler));
    }

    // 订阅全部解析器原始输入
    void SubscribeAll(RecordHandler handler) {
        if (!handler) {
            return;
        }
        wildcard_handlers_.push_back(std::move(handler));
    }

    // 发布一条完整 DataRecord 到快照中心（仅写入快照中心，不触发二次外部广播）
    void Publish(DataRecord record) {
        if (publish_sink_) {
            publish_sink_(std::move(record));
        }
    }

    // 便捷发布接口：支持零拷贝直接复用原始 payload 指针，或传入新构造的 payload
    void Publish(DataType data_type,
                 const std::string& topic,
                 int64_t data_ts_ms,
                 std::shared_ptr<const DataPayload> payload,
                 int64_t arrival_ts_ms = -1) {
        DataRecord record;
        record.data_type = data_type;
        record.topic = topic;
        record.data_ts_ms = data_ts_ms;
        record.arrival_ts_ms = (arrival_ts_ms < 0) ? data_ts_ms : arrival_ts_ms;
        record.payload = std::move(payload);
        Publish(std::move(record));
    }

    // 访问当前工作区参数配置（第一层为分组名，第二层为参数键值）
    const JsonValue& Config() const { return config_; }

    // 读取指定分组下的布尔参数（若不存在或类型不匹配则返回默认值）
    bool GetBoolParam(const std::string& group,
                      const std::string& key,
                      bool default_value = false) const {
        const JsonValue* grp = config_.FindField(group);
        if (grp == nullptr || !grp->IsObject()) {
            return default_value;
        }
        const JsonValue* val = grp->FindField(key);
        if (val == nullptr || !val->AsBool().has_value()) {
            return default_value;
        }
        return *val->AsBool();
    }

    // 读取指定分组下的字符串参数（若不存在或类型不匹配则返回默认值）
    std::string GetStringParam(const std::string& group,
                               const std::string& key,
                               const std::string& default_value = "") const {
        const JsonValue* grp = config_.FindField(group);
        if (grp == nullptr || !grp->IsObject()) {
            return default_value;
        }
        const JsonValue* val = grp->FindField(key);
        if (val == nullptr || !val->AsString().has_value()) {
            return default_value;
        }
        return *val->AsString();
    }

    // 框架内部调用：将解析器重排后的原始输入分发给当前仿真实例已注册的订阅回调
    void DispatchInput(const DataRecord& record) const {
        if (const auto it = exact_handlers_.find({record.data_type, record.topic});
            it != exact_handlers_.end()) {
            for (const auto& handler : it->second) {
                handler(record);
            }
        }
        if (const auto it = type_handlers_.find(record.data_type); it != type_handlers_.end()) {
            for (const auto& handler : it->second) {
                handler(record);
            }
        }
        for (const auto& handler : wildcard_handlers_) {
            handler(record);
        }
    }

    bool HasSubscribers() const {
        return !exact_handlers_.empty() || !type_handlers_.empty() || !wildcard_handlers_.empty();
    }

private:
    JsonValue config_;
    PublishSink publish_sink_;

    std::map<TopicKey, std::vector<RecordHandler>> exact_handlers_;
    std::map<DataType, std::vector<RecordHandler>> type_handlers_;
    std::vector<RecordHandler> wildcard_handlers_;
};

// 生成默认工作区参数配置 Schema（包含 parser 解析器开关组 + simulation 投喂模式/模拟速度组）
WorkspaceConfigSchema BuildDefaultWorkspaceSchema();

// 生成默认解析器与仿真参数配置 JSON 对象
JsonValue BuildDefaultParserConfig();

// 将落盘的 config.json 合并到工作区默认配置模板之上（保留用户修改与额外扩展分组）
JsonValue MergeWorkspaceConfig(const JsonValue& defaults, const JsonValue& persisted);

// 判断指定解析器在当前工作区配置中是否启用（缺省为启用）
bool IsParserEnabledInConfig(const JsonValue& config, const std::string& parser_name);

// 从工作区 config.json 读取投喂模式（默认 Follow Playback）与固定模拟倍速（默认 1x）
std::string GetFeedModeFromConfig(const JsonValue& config);
std::string GetFixedSimSpeedFromConfig(const JsonValue& config);

// C++ 仿真工作区接口：
// 每个具名 Workspace 除了拥有独立的 UI 布局文件（layout.json）与参数配置文件（config.json）外，
// 还可以绑定一个 C++ 仿真实例：
// - 通过 ConfigSchema() 声明本工作区专属的参数界面描述（checkbox / dropdown / radio / text_input）；
// - 通过 OnStart(ctx) 订阅解析器原始输入并驱动同步或异步算法，通过线程安全的 ctx.Publish() 发布到快照中心；
// - 整个实例存活于 Play -> Stop 会话期间，保证异步算法尾部结果完整回写。
class ISimulationWorkspace {
public:
    virtual ~ISimulationWorkspace() = default;

    // 工作区唯一名称（与 UI Workspace 列表、布局文件与 config.json 绑定）
    virtual std::string Name() const = 0;

    // 返回本工作区的参数配置 Schema（决定 Configuration 窗口如何渲染各分组与控件）
    virtual WorkspaceConfigSchema ConfigSchema() const { return BuildDefaultWorkspaceSchema(); }

    // 返回本工作区的默认参数配置 JSON（默认直接由 ConfigSchema() 推导生成）
    virtual JsonValue DefaultConfig() const { return ConfigSchema().BuildDefaultConfig(); }

    // 每次点击 Play 启动新一轮回放会话时触发：在此注册订阅回调、初始化算法/工作线程
    virtual void OnStart(SimulationContext& ctx) = 0;

    // 每次点击 Stop 结束回放会话时触发：安全停止算法工作线程并释放内部缓存
    virtual void OnStop() {}
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_SIMULATION_WORKSPACE_H_
