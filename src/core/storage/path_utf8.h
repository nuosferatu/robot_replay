#ifndef ROBOT_REPLAY_CORE_STORAGE_PATH_UTF8_H_
#define ROBOT_REPLAY_CORE_STORAGE_PATH_UTF8_H_

#include <filesystem>
#include <string>
#include <string_view>

namespace robot_replay {

// 将 UTF-8 编码字符串安全转换为跨平台 std::filesystem::path（Windows 上自动转为 UTF-16 宽路径，
// 避免非 ASCII 目录/用户名在默认 ANSI 代码页下乱码）
inline std::filesystem::path PathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size())
    );
}

// 将跨平台 std::filesystem::path 统一序列化为 UTF-8 编码 std::string
inline std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_PATH_UTF8_H_
