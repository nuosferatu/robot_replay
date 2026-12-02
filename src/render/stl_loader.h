#ifndef ROBOT_REPLAY_RENDER_STL_LOADER_H_
#define ROBOT_REPLAY_RENDER_STL_LOADER_H_

#include <array>
#include <string>
#include <vector>

namespace robot_replay {

struct StlTriangle {
    std::array<float, 3> normal{0.0f, 0.0f, 1.0f};
    std::array<float, 3> v0{0.0f, 0.0f, 0.0f};
    std::array<float, 3> v1{0.0f, 0.0f, 0.0f};
    std::array<float, 3> v2{0.0f, 0.0f, 0.0f};
};

// 解析二进制或 ASCII STL 文件（支持相对路径按当前工作目录与源码根目录解析）
bool LoadStlTriangles(const std::string& path_str,
                      std::vector<StlTriangle>& out_triangles,
                      std::string& out_error);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_RENDER_STL_LOADER_H_
