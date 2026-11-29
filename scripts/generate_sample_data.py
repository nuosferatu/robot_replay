#!/usr/bin/env python3
"""生成 Robot Replay 标准模拟测试数据集的独立脚本。

包含：
1. pointcloud.bin：二进制地面扇形抖动点云（10Hz，带魔数 RRPC 与局部乱序）；
2. pose.txt：限定半径内的平滑随机游走位姿（20Hz，带局部乱序）；
3. runtime.log：混合 DISPATCH/DEBUG/INFO/WARN/ERROR 文本日志（含同毫秒多条日志与局部乱序）；
4. details.txt：多 Topic、变长 key-value 文本详情数据（含局部乱序）；
5. cam_front/：单目带时间戳 PNG 图片目录（每帧 1 张图，含干扰文件测试过滤）；
6. cam_stereo/：双目带时间戳 PNG 图片目录（含正常双目配对、缺右目与缺左目单图保留场景）。
"""

import argparse
import math
import pathlib
import struct
import zlib

POINTCLOUD_BIN_MAGIC = 0x52525043  # 'RRPC'
POINTCLOUD_BIN_VERSION = 1


class DeterministicRng:
    """轻量确定性伪随机数生成器，保证每次生成结果可完全复现。"""

    def __init__(self, seed: int = 20261128) -> None:
        self._state = seed & 0xFFFFFFFFFFFFFFFF

    def next_signed_unit(self) -> float:
        self._state = (
            self._state * 6364136223846793005 + 1442695040888963407
        ) & 0xFFFFFFFFFFFFFFFF
        bits = (self._state >> 32) & 0xFFFFFFFF
        return (bits / 0xFFFFFFFF) * 2.0 - 1.0


def apply_local_out_of_order(items: list) -> None:
    """在相邻 2~3 帧内注入轻微乱序，用于检验双层滑动重排 Buffer 的纠序能力。"""
    i = 3
    while i + 2 < len(items):
        items[i], items[i + 2] = items[i + 2], items[i]
        i += 7
    i = 5
    while i + 1 < len(items):
        items[i], items[i + 1] = items[i + 1], items[i]
        i += 11


def generate_sample_dataset(
    target_dir: pathlib.Path,
    frame_count: int = 12000,
    start_ts_ms: int = 1700000000000,
) -> None:
    target_dir.mkdir(parents=True, exist_ok=True)
    rng = DeterministicRng(20261128)

    clouds = []
    poses = []
    logs = []

    # 1. 生成机器人前方小扇形地面点云（10Hz，每帧带微小扰动便于 base_link 观察帧间差异）
    cloud_period_ms = 100
    ring_count = 10
    sector_rays = 22

    for i in range(frame_count):
        ts_ms = start_ts_ms + i * cloud_period_ms
        frame_jitter_x = rng.next_signed_unit() * 0.04
        frame_jitter_y = rng.next_signed_unit() * 0.04

        points = []
        for r_idx in range(ring_count):
            radius = 1.2 + r_idx * 0.55
            for a_idx in range(sector_rays):
                ratio = a_idx / float(sector_rays - 1)
                angle = math.radians(-55.0 + ratio * 110.0)
                noise_r = rng.next_signed_unit() * 0.035
                noise_z = rng.next_signed_unit() * 0.025

                px = (radius + noise_r) * math.cos(angle) + frame_jitter_x
                py = (radius + noise_r) * math.sin(angle) + frame_jitter_y
                pz = 0.04 + noise_z + 0.015 * math.sin(i * 0.3 + radius)
                intensity = 0.5 + 0.5 * ratio
                points.append((px, py, pz, intensity))

        clouds.append((ts_ms, i + 1, points))
        logs.append((
            ts_ms,
            "DISPATCH",
            "lidar_driver.cc:142",
            f"dispatch /input/lidar/front_ground frame={i + 1} points={len(points)}",
        ))

    # 2. 生成限定半径内的平滑随机游走位姿（20Hz，每 50ms 一帧，偶数帧与点云同毫秒）
    # 以旧版 12 秒日志相对原点的最大距离（约 9.19m）为界，将整段长时轨迹严格控制在 8.8m 半径内转向游走
    pose_period_ms = 50
    pose_dt = pose_period_ms / 1000.0
    pose_count = frame_count * 2
    pose_rng = DeterministicRng(20261129)

    max_radius = 8.8
    soft_radius = 5.2
    speed = 0.75
    max_omega = 1.4

    x = 0.0
    y = 0.0
    yaw = 0.85
    omega = 0.0
    wander_omega = 0.0
    target_omega = 0.45
    hold_steps = 30

    for i in range(pose_count):
        ts_ms = start_ts_ms + i * pose_period_ms

        poses.append((ts_ms, i + 1, x, y, 0.0, yaw))
        logs.append((
            ts_ms,
            "DISPATCH",
            "localization_node.cc:88",
            f"dispatch /input/localization/pose frame={i + 1} x={x:.2f} y={y:.2f} yaw={yaw:.2f}",
        ))

        if i % 5 == 0:
            logs.append((
                ts_ms,
                "DEBUG",
                "planner_core.cc:214",
                "debug horizon check ok, active_waypoints=12",
            ))
        if i % 10 == 0:
            logs.append((
                ts_ms,
                "INFO",
                "state_machine.cc:64",
                "broadcast robot_state=CRUISING speed=0.75m/s",
            ))
        if i % 23 == 7:
            logs.append((
                ts_ms + 10,
                "WARN",
                "imu_sync.cc:119",
                "jitter exceeded threshold (14ms), using nearest pose",
            ))
        if i % 37 == 19:
            logs.append((
                ts_ms + 15,
                "ERROR",
                "obstacle_tracker.cc:308",
                "tracking timeout on cluster_id=4, fallback triggered",
            ))

        # 更新随机转向目标，使机器人在限定半径内做出多样化的曲线、S 弯与回环运动
        hold_steps -= 1
        if hold_steps <= 0:
            hold_steps = 25 + int((pose_rng.next_signed_unit() + 1.0) * 35.0)
            target_omega = pose_rng.next_signed_unit() * 0.95
        wander_omega += (target_omega - wander_omega) * 0.07 + pose_rng.next_signed_unit() * 0.03
        wander_omega = max(-1.05, min(1.05, wander_omega))

        # 接近边界时平滑向圆心偏转，确保轨迹始终留在半径范围内且不贴边空转
        r = math.hypot(x, y)
        desired_omega = wander_omega
        if r > soft_radius:
            radial_ratio = min(1.0, (r - soft_radius) / (max_radius - soft_radius))
            to_center = math.atan2(-y, -x)
            heading_err = math.atan2(math.sin(to_center - yaw), math.cos(to_center - yaw))
            outward = (x * math.cos(yaw) + y * math.sin(yaw)) / r
            if outward > -0.25:
                if abs(heading_err) > 2.85:
                    turn_dir = 1.0 if (omega >= 0.0) else -1.0
                    return_omega = turn_dir * max_omega
                else:
                    return_omega = max(-max_omega, min(max_omega, heading_err * 2.2))
                outward_factor = max(0.0, min(1.0, (outward + 0.25) / 0.85))
                blend = min(1.0, (radial_ratio ** 1.4) * outward_factor * 1.6)
                desired_omega = (1.0 - blend) * wander_omega + blend * return_omega

        # 临近最大半径时提高转向响应，避免惯性冲出边界
        response = 0.65 if r > (max_radius - 1.0) else 0.25
        omega += (desired_omega - omega) * response
        omega = max(-max_omega, min(max_omega, omega))

        mid_yaw = yaw + 0.5 * omega * pose_dt
        x += speed * math.cos(mid_yaw) * pose_dt
        y += speed * math.sin(mid_yaw) * pose_dt
        yaw = math.atan2(math.sin(yaw + omega * pose_dt), math.cos(yaw + omega * pose_dt))

    # 3. 注入局部相邻帧乱序
    apply_local_out_of_order(clouds)
    apply_local_out_of_order(poses)
    apply_local_out_of_order(logs)

    # 4. 写出二进制点云文件 pointcloud.bin
    point_struct = struct.Struct("<" + "ffff" * (ring_count * sector_rays))
    with (target_dir / "pointcloud.bin").open("wb") as fp:
        fp.write(struct.pack("<II", POINTCLOUD_BIN_MAGIC, POINTCLOUD_BIN_VERSION))
        for ts_ms, frame_id, points in clouds:
            fp.write(struct.pack("<qQII", ts_ms, frame_id, len(points), 0))
            flat = [v for pt in points for v in pt]
            fp.write(point_struct.pack(*flat))

    # 5. 写出文本位姿文件 pose.txt
    with (target_dir / "pose.txt").open("w", encoding="utf-8") as fp:
        fp.write("# timestamp_ms frame_id x y z yaw_rad\n")
        for ts_ms, frame_id, x, y, z, yaw in poses:
            fp.write(f"{ts_ms} {frame_id} {x:.5f} {y:.5f} {z:.5f} {yaw:.5f}\n")

    # 6. 写出文本运行日志 runtime.log
    with (target_dir / "runtime.log").open("w", encoding="utf-8") as fp:
        fp.write("# timestamp_ms|LEVEL|source|message\n")
        for ts_ms, tag, source, message in logs:
            fp.write(f"{ts_ms}|{tag}|{source}|{message}\n")

    # 7. 生成 Details 文本文件与单目/双目测试图片目录
    generate_details_and_images_dataset(target_dir, frame_count, start_ts_ms)
    # 8. 生成全 15 种 2D/3D 几何图元测试文件 markers.txt
    generate_markers_dataset(target_dir, frame_count, start_ts_ms)


# 5x7 极简点阵字模（用于零第三方依赖在测试 PNG 上绘制清晰可读的帧号与 L/R/F 标记）
PIXEL_FONT_5X7 = {
    "0": ["01110", "10001", "10011", "10101", "11001", "10001", "01110"],
    "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    "2": ["01110", "10001", "00001", "00110", "01000", "10000", "11111"],
    "3": ["11110", "00001", "00001", "01110", "00001", "00001", "11110"],
    "4": ["00010", "00110", "01010", "10010", "11111", "00010", "00010"],
    "5": ["11111", "10000", "11110", "00001", "00001", "10001", "01110"],
    "6": ["01110", "10000", "11110", "10001", "10001", "10001", "01110"],
    "7": ["11111", "00001", "00010", "00100", "01000", "01000", "01000"],
    "8": ["01110", "10001", "10001", "01110", "10001", "10001", "01110"],
    "9": ["01110", "10001", "10001", "01111", "00001", "00001", "01110"],
    "F": ["11111", "10000", "11110", "10000", "10000", "10000", "10000"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "#": ["01010", "11111", "01010", "01010", "11111", "01010", "00000"],
    " ": ["00000", "00000", "00000", "00000", "00000", "00000", "00000"],
}


def write_rgb_png(path: pathlib.Path, width: int, height: int, pixels: bytearray) -> None:
    """使用纯 Python 标准库写出标准 RGB PNG 图片文件。"""

    def make_chunk(chunk_type: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)

    raw_rows = bytearray()
    stride = width * 3
    for y in range(height):
        raw_rows.append(0)  # Filter type 0 (None)
        row_start = y * stride
        raw_rows.extend(pixels[row_start : row_start + stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    compressed = zlib.compress(bytes(raw_rows), level=6)
    png_bytes = (
        b"\x89PNG\r\n\x1a\n"
        + make_chunk(b"IHDR", ihdr)
        + make_chunk(b"IDAT", compressed)
        + make_chunk(b"IEND", b"")
    )
    path.write_bytes(png_bytes)


def render_test_camera_png(
    path: pathlib.Path,
    label: str,
    frame_idx: int,
    base_rgb: tuple[int, int, int],
    accent_rgb: tuple[int, int, int],
    width: int = 160,
    height: int = 96,
) -> None:
    """渲染带渐变背景、动态进度条与清晰点阵文字标签的测试相机图像。"""
    pixels = bytearray(width * height * 3)
    bar_x = 12 + (frame_idx * 9) % (width - 36)

    for y in range(height):
        t_y = y / float(max(1, height - 1))
        for x in range(width):
            t_x = x / float(max(1, width - 1))
            r = int(base_rgb[0] * (0.55 + 0.45 * t_x) + 18 * (1.0 - t_y))
            g = int(base_rgb[1] * (0.55 + 0.45 * t_y) + 12 * t_x)
            b = int(base_rgb[2] * (0.60 + 0.40 * (1.0 - t_x)))

            # 顶部装饰条
            if y < 14:
                r, g, b = accent_rgb
            # 底部移动滑块（肉眼直观感受回放帧变化）
            elif height - 18 <= y <= height - 10 and bar_x <= x <= bar_x + 20:
                r, g, b = accent_rgb
            # 简单网格参考线
            elif x % 32 == 0 or y % 32 == 0:
                r = min(255, r + 18)
                g = min(255, g + 18)
                b = min(255, b + 18)

            idx = (y * width + x) * 3
            pixels[idx] = max(0, min(255, r))
            pixels[idx + 1] = max(0, min(255, g))
            pixels[idx + 2] = max(0, min(255, b))

    # 绘制点阵文字（缩放 2x）
    scale = 2
    cursor_x = 12
    cursor_y = 28
    for ch in label:
        glyph = PIXEL_FONT_5X7.get(ch, PIXEL_FONT_5X7[" "])
        for gy, row in enumerate(glyph):
            for gx, bit in enumerate(row):
                if bit != "1":
                    continue
                for sy in range(scale):
                    for sx in range(scale):
                        px = cursor_x + gx * scale + sx
                        py = cursor_y + gy * scale + sy
                        if 0 <= px < width and 0 <= py < height:
                            idx = (py * width + px) * 3
                            pixels[idx] = 242
                            pixels[idx + 1] = 246
                            pixels[idx + 2] = 250
        cursor_x += (5 + 1) * scale

    write_rgb_png(path, width, height, pixels)


def generate_details_and_images_dataset(
    target_dir: pathlib.Path,
    frame_count: int = 12000,
    start_ts_ms: int = 1700000000000,
    image_frame_count: int = 60,
) -> None:
    """生成 details.txt、cam_front/（单目）与 cam_stereo/（双目含缺图场景）测试数据。"""
    target_dir.mkdir(parents=True, exist_ok=True)

    # 1. 生成多 Topic、变长 key-value 的 details.txt（与主数据集时间戳对齐）
    details_rows: list[tuple[int, str, list[tuple[str, str]]]] = []
    modes = ["CRUISING", "TURNING", "ALIGNING", "CRUISING"]
    for i in range(frame_count):
        ts_ms = start_ts_ms + i * 100

        # Topic A：/input/details/vehicle_state（10Hz，键值对数量随帧动态变化 3~6 项）
        speed = 0.72 + 0.08 * math.sin(i * 0.15)
        battery = max(15.0, 96.0 - i * 0.005)
        veh_entries: list[tuple[str, str]] = [
            ("mode", modes[i % len(modes)]),
            ("speed_mps", f"{speed:.3f}"),
            ("battery_pct", f"{battery:.1f}%"),
        ]
        if i % 2 == 0:
            veh_entries.append(("steering_deg", f"{12.0 * math.sin(i * 0.2):.2f}"))
        if i % 3 == 0:
            veh_entries.append(("motor_temp_c", f"{38.5 + (i % 7) * 0.4:.1f}"))
        if i % 11 == 0:
            veh_entries.append(("notice", f"soft_brake_check frame={i + 1}"))
        details_rows.append((ts_ms, "/input/details/vehicle_state", veh_entries))

        # Topic B：/input/details/planner_diag（5Hz，每 200ms 一帧，方便测试 100ms Decay 过期消失效果）
        if i % 2 == 0:
            plan_entries: list[tuple[str, str]] = [
                ("planner_state", "TRACKING" if (i % 8 != 0) else "REPLANNING"),
                ("active_waypoints", str(10 + (i % 6))),
            ]
            if i % 4 == 0:
                plan_entries.append(("nearest_obstacle_m", f"{2.1 + (i % 5) * 0.35:.2f}"))
                plan_entries.append(("solve_time_ms", f"{3.2 + (i % 9) * 0.4:.1f}"))
            if i % 8 == 0:
                plan_entries.append(("replan_reason", "dynamic_corridor_shift"))
            details_rows.append((ts_ms, "/input/details/planner_diag", plan_entries))

        # Topic C：/input/details/camera_params（2Hz，每 500ms 一帧，模拟相机标定参数与动态曝光条目）
        if i % 5 == 0:
            cam_entries: list[tuple[str, str]] = [
                ("resolution", "1280x720"),
                ("intrinsics", "fx=615.4, fy=615.2, cx=640.0, cy=360.0"),
                ("exposure_us", str(4200 + (i % 10) * 150)),
            ]
            if i % 10 == 0:
                cam_entries.append(("distortion", "k1=-0.042, k2=0.011, p1=0.000, p2=0.000"))
                cam_entries.append(("stereo_baseline_m", "0.120"))
            details_rows.append((ts_ms, "/input/details/camera_params", cam_entries))

    apply_local_out_of_order(details_rows)
    with (target_dir / "details.txt").open("w", encoding="utf-8") as fp:
        fp.write("# timestamp_ms|topic|key1=val1|key2=val2|...\n")
        for ts_ms, topic, entries in details_rows:
            kv_part = "|".join(f"{k}={v}" for k, v in entries)
            fp.write(f"{ts_ms}|{topic}|{kv_part}\n")

    # 2. 生成单目图片目录 cam_front/（每帧 1 张图，含 1 个不合规干扰文件测试过滤）
    front_dir = target_dir / "cam_front"
    front_dir.mkdir(parents=True, exist_ok=True)
    for old_file in front_dir.iterdir():
        if old_file.is_file():
            old_file.unlink()

    actual_img_frames = min(frame_count, max(1, image_frame_count))
    for i in range(actual_img_frames):
        ts_ms = start_ts_ms + i * 200
        render_test_camera_png(
            front_dir / f"{ts_ms}_front.png",
            f"F #{i + 1:02d}",
            i,
            base_rgb=(28, 66, 78),
            accent_rgb=(44, 188, 210),
        )
    # 干扰文件：不符合 <ts>_front.<img_ext> 命名，应被 MonoImageDirParser 自动忽略
    (front_dir / "ignored_readme.txt").write_text("non-image file ignored by parser\n", encoding="utf-8")

    # 3. 生成双目图片目录 cam_stereo/（包含左右目完整配对、缺右目单左图、缺左目单右图三种情况）
    stereo_dir = target_dir / "cam_stereo"
    stereo_dir.mkdir(parents=True, exist_ok=True)
    for old_file in stereo_dir.iterdir():
        if old_file.is_file():
            old_file.unlink()

    for i in range(actual_img_frames):
        ts_ms = start_ts_ms + i * 200
        # i % 5 == 2：仅生成左图（缺右目）；i % 5 == 4：仅生成右图（缺左目）；其余成对生成
        has_left = (i % 5 != 4)
        has_right = (i % 5 != 2)
        if has_left:
            render_test_camera_png(
                stereo_dir / f"{ts_ms}_left.png",
                f"L #{i + 1:02d}",
                i,
                base_rgb=(32, 54, 96),
                accent_rgb=(76, 152, 245),
            )
        if has_right:
            render_test_camera_png(
                stereo_dir / f"{ts_ms}_right.png",
                f"R #{i + 1:02d}",
                i,
                base_rgb=(88, 52, 28),
                accent_rgb=(242, 162, 56),
            )
    (stereo_dir / "bad_name.png").write_text("not a timestamped stereo file\n", encoding="utf-8")


def generate_markers_dataset(
    target_dir: pathlib.Path,
    frame_count: int = 12000,
    start_ts_ms: int = 1700000000000,
    marker_frame_count: int = 300,
) -> None:
    """生成 markers.txt 测试文件，覆盖全部 15 种 2D/3D 几何图元及单行/多行文本（世界坐标）。"""
    target_dir.mkdir(parents=True, exist_ok=True)
    actual_frames = min(frame_count, max(1, marker_frame_count))

    lines: list[str] = [
        "# Robot Replay MarkerArray text format: <timestamp_ms> <primitive_type> <args...>",
        "# 2D (z=0): rect_2d x y w h [yaw] | circle_2d x y r | line_2d x0 y0 x1 y1 | arrow_2d x0 y0 x1 y1",
        "#           triangle_2d x0 y0 x1 y1 x2 y2 | polygon_2d x0 y0 x1 y1 x2 y2 ... | text_2d x y h yaw text",
        "# 3D:       sphere_3d x y z r | cube_3d x y z sx sy sz [r p y] | cone_3d x0 y0 z0 x1 y1 z1 r",
        "#           cylinder_3d x0 y0 z0 x1 y1 z1 r | line_3d x0 y0 z0 x1 y1 z1 | arrow_3d x0 y0 z0 x1 y1 z1",
        "#           polygon_3d x0 y0 z0 x1 y1 z1 x2 y2 z2 ... | text_3d x y z h text",
    ]

    for i in range(actual_frames):
        ts_ms = start_ts_ms + i * 100
        phase = i * 0.12
        pulse = 0.25 * math.sin(phase)

        # ---- 2D 基础图元（分布在 Y < 0 区域，便于直观对比观察） ----
        lines.append(f"{ts_ms} rect_2d {-6.0:.3f} {-4.0:.3f} 1.400 0.900 {phase * 0.4:.4f}")
        lines.append(f"{ts_ms} circle_2d {-3.5:.3f} {-4.0:.3f} {0.65 + 0.15 * math.sin(phase):.3f}")
        lines.append(f"{ts_ms} line_2d -1.800 -4.600 -0.200 {-3.4 + pulse:.3f}")
        lines.append(f"{ts_ms} arrow_2d 0.800 -4.200 {2.1 + 0.3 * math.cos(phase):.3f} {-3.5 + 0.3 * math.sin(phase):.3f}")
        lines.append(f"{ts_ms} triangle_2d 3.200 -4.600 4.600 -4.600 3.900 {-3.3 + pulse:.3f}")
        # 凹五边形测试耳切三角化
        lines.append(
            f"{ts_ms} polygon_2d 5.400 -4.600 6.800 -4.600 6.600 -3.200 6.100 -3.900 5.500 -3.200"
        )
        # 2D 单行文本 + 多行文本（\n 转义换行，基准点为最后一行左下角）
        lines.append(f"{ts_ms} text_2d -6.600 -6.000 0.420 0.000 2D_Ground Frame #{i + 1}")
        lines.append(
            f"{ts_ms} text_2d 0.800 -6.000 0.380 0.000 MultiLine 2D\\nAnchor=BottomLeft (ts={i * 100}ms)"
        )

        # ---- 3D 基础图元（分布在 Y > 0 区域） ----
        lines.append(f"{ts_ms} sphere_3d -6.000 4.000 {0.75 + 0.2 * math.sin(phase):.3f} 0.550")
        lines.append(
            f"{ts_ms} cube_3d -3.500 4.000 0.700 1.100 0.800 1.000 0.000 0.200 {phase * 0.5:.4f}"
        )
        lines.append(
            f"{ts_ms} cone_3d -1.000 4.000 0.000 -1.000 4.000 {1.40 + pulse:.3f} 0.500"
        )
        lines.append(
            f"{ts_ms} cylinder_3d 1.500 4.000 0.000 1.500 4.000 {1.25 + pulse:.3f} 0.400"
        )
        lines.append(f"{ts_ms} line_3d 3.200 3.400 0.200 4.500 4.600 {1.40 + pulse:.3f}")
        lines.append(
            f"{ts_ms} arrow_3d 5.200 3.500 0.300 {6.4 + 0.25 * math.cos(phase):.3f} 4.500 {1.35 + pulse:.3f}"
        )
        lines.append(
            f"{ts_ms} polygon_3d -1.000 6.200 0.200 0.600 6.200 0.400 0.800 7.200 1.200 -0.800 7.200 1.000"
        )
        # 3D 朝向相机单行文本 + 多行文本
        lines.append(f"{ts_ms} text_3d -6.000 4.000 1.700 0.380 3D_Billboard #{i + 1}")
        lines.append(
            f"{ts_ms} text_3d 1.500 4.000 1.750 0.340 3D MultiLine\\nBottomLeft Anchor"
        )

    (target_dir / "markers.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> None:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Generate sample Robot Replay log dataset.")
    parser.add_argument(
        "--out",
        type=pathlib.Path,
        default=repo_root / "sample_data" / "demo_run",
        help="Output directory for generated log files.",
    )
    parser.add_argument(
        "--frames",
        type=int,
        default=12000,
        help="Number of point cloud frames (10Hz; default 12000 = 20 minutes).",
    )
    parser.add_argument(
        "--start-ts",
        type=int,
        default=1700000000000,
        help="Starting timestamp in milliseconds.",
    )
    parser.add_argument(
        "--only-details-images",
        action="store_true",
        help="Only generate details.txt, cam_front/, and cam_stereo/ without rewriting binary pointcloud.",
    )
    parser.add_argument(
        "--only-markers",
        action="store_true",
        help="Only generate markers.txt without rewriting other files.",
    )
    args = parser.parse_args()

    if args.only_markers:
        generate_markers_dataset(args.out, args.frames, args.start_ts)
    elif args.only_details_images:
        generate_details_and_images_dataset(args.out, args.frames, args.start_ts)
    else:
        generate_sample_dataset(args.out, args.frames, args.start_ts)
    print(f"Generated sample dataset in: {args.out}")


if __name__ == "__main__":
    main()
