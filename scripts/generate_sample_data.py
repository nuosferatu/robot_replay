#!/usr/bin/env python3
"""生成 Robot Replay 标准模拟测试数据集的独立脚本。

包含：
1. pointcloud.bin：二进制地面扇形抖动点云（10Hz，带魔数 RRPC 与局部乱序）；
2. pose.txt：文本 S 形运动轨迹位姿（20Hz，带局部乱序）；
3. runtime.log：混合 DISPATCH/DEBUG/INFO/WARN/ERROR 文本日志（含同毫秒多条日志与局部乱序）。
"""

import argparse
import math
import pathlib
import struct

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
    frame_count: int = 120,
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

    # 2. 生成平滑 S 形轨迹位姿（20Hz，每 50ms 一帧，偶数帧与点云同毫秒）
    pose_period_ms = 50
    pose_count = frame_count * 2
    for i in range(pose_count):
        ts_ms = start_ts_ms + i * pose_period_ms
        t_sec = i * 0.05
        x = t_sec * 0.75
        y = 2.6 * math.sin(t_sec * 0.45)
        dx = 0.75
        dy = 2.6 * 0.45 * math.cos(t_sec * 0.45)
        yaw = math.atan2(dy, dx)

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

    # 3. 注入局部相邻帧乱序
    apply_local_out_of_order(clouds)
    apply_local_out_of_order(poses)
    apply_local_out_of_order(logs)

    # 4. 写出二进制点云文件 pointcloud.bin
    with (target_dir / "pointcloud.bin").open("wb") as fp:
        fp.write(struct.pack("<II", POINTCLOUD_BIN_MAGIC, POINTCLOUD_BIN_VERSION))
        for ts_ms, frame_id, points in clouds:
            fp.write(struct.pack("<qQII", ts_ms, frame_id, len(points), 0))
            for px, py, pz, intensity in points:
                fp.write(struct.pack("<ffff", px, py, pz, intensity))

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


def main() -> None:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Generate sample Robot Replay log dataset.")
    parser.add_argument(
        "--out",
        type=pathlib.Path,
        default=repo_root / "sample_data" / "demo_run",
        help="Output directory for generated log files.",
    )
    parser.add_argument("--frames", type=int, default=120, help="Number of point cloud frames.")
    parser.add_argument(
        "--start-ts",
        type=int,
        default=1700000000000,
        help="Starting timestamp in milliseconds.",
    )
    args = parser.parse_args()

    generate_sample_dataset(args.out, args.frames, args.start_ts)
    print(f"Generated sample dataset in: {args.out}")


if __name__ == "__main__":
    main()
