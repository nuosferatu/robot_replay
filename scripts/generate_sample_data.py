#!/usr/bin/env python3
"""生成 Robot Replay 标准模拟测试数据集的独立脚本。

包含：
1. pointcloud.bin：二进制地面扇形抖动点云（10Hz，带魔数 RRPC 与局部乱序）；
2. pose.txt：限定半径内的平滑随机游走位姿（20Hz，带局部乱序）；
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
    args = parser.parse_args()

    generate_sample_dataset(args.out, args.frames, args.start_ts)
    print(f"Generated sample dataset in: {args.out}")


if __name__ == "__main__":
    main()
