#!/usr/bin/env python3

"""Manage Robot Replay containers from a Docker image archive using curses."""

from __future__ import annotations

import argparse
import curses
from dataclasses import dataclass
import grp
import json
import os
from pathlib import Path
import pwd
import re
import shutil
import signal
import stat
import subprocess
import sys
import textwrap
import time


PROJECT_ROOT = Path(__file__).resolve().parent.parent
DOCKER_DIR = PROJECT_ROOT / "docker"
VERSIONED_ARCHIVE_PATTERN = re.compile(r"^docker-v([0-9]+)\.tar\.gz$")
VERSION_ARG_PATTERN = re.compile(r"^v[0-9]+$")
ENTER_KEYS = (10, 13, curses.KEY_ENTER)
TOGGLE_SCOPE = -1
NAME_PATTERN = re.compile(r"[a-zA-Z0-9][a-zA-Z0-9_.-]*")
MENU_OPTIONS = [" Start Container", "   New Container", "Remove Container"]
NAME_RULES = ("- Length > 0", "- Start with a letter or digit",
              "- Use a-z, A-Z, 0-9, _, -, .", "- Unique in Docker")
RED_COLOR_PAIR = 1
BLUE_COLOR_PAIR = 2
GREEN_COLOR_PAIR = 3
RED_BLINK_INTERVAL = 0.18
RED_BLINK_STEPS = 6
RIGHT_CONTENT_ROW = 4

# 容器内为 COPY_LOG_HERE 共享日志目录补充 GTK 收藏书签，方便文件对话框一键定位
CONTAINER_BOOKMARK_SETUP = textwrap.dedent("""\
    import os
    from pathlib import Path

    log_dir = Path("/workspace/COPY_LOG_HERE")
    if log_dir.is_dir():
        config_dir = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        bookmarks = config_dir / "gtk-3.0" / "bookmarks"
        bookmarks.parent.mkdir(parents=True, exist_ok=True)
        uri = log_dir.as_uri()
        with bookmarks.open("a+", encoding="utf-8", newline="") as bookmark_file:
            bookmark_file.seek(0)
            content = bookmark_file.read()
            if not any(line.partition(" ")[0].rstrip("/") == uri for line in content.splitlines()):
                if content and not content.endswith("\\n"):
                    bookmark_file.write("\\n")
                bookmark_file.write(f"{uri} COPY_LOG_HERE\\n")
""")

# 进入容器时初始化非 root 用户 HOME / XDG_RUNTIME_DIR / .bashrc 与共享日志书签
CONTAINER_SHELL = [
    "/bin/bash", "-c",
    'set -e\n'
    'mkdir -p -m 700 "$HOME" "${XDG_CONFIG_HOME:-$HOME/.config}" "${XDG_CACHE_HOME:-$HOME/.cache}"\n'
    'if [ -n "${XDG_RUNTIME_DIR:-}" ]; then mkdir -p -m 700 "$XDG_RUNTIME_DIR"; fi\n'
    'if [ ! -e "$HOME/.bashrc" ] && [ -f /etc/skel/.bashrc ]; then cp /etc/skel/.bashrc "$HOME/.bashrc"; fi\n'
    f"/usr/bin/python3 -I - <<'PY'\n{CONTAINER_BOOKMARK_SETUP}PY\n"
    'exec /bin/bash',
]

# 仅在进入容器前以 root 在容器根目录下补齐宿主机 UID/GID 与 DRI 属组，消除 "I have no name!" 与 groups 报错
CONTAINER_USER_SETUP = textwrap.dedent("""\
    import grp
    import pwd
    import subprocess
    import sys

    uid, gid = int(sys.argv[1]), int(sys.argv[2])
    username, groupname, home = sys.argv[3:6]
    extra_group_specs = sys.argv[6:]
    if uid <= 0 or gid < 0:
        raise SystemExit("A regular host UID and a valid GID are required.")

    def lookup(function, key):
        try:
            return function(key)
        except KeyError:
            return None

    by_name = lookup(pwd.getpwnam, username)
    by_uid = lookup(pwd.getpwuid, uid)
    if by_name and by_name.pw_uid != uid:
        raise SystemExit(f"Container username {username} already belongs to UID {by_name.pw_uid}.")
    if by_uid and by_uid.pw_name != username:
        raise SystemExit(f"Container UID {uid} already belongs to {by_uid.pw_name}.")
    if by_name and (by_name.pw_gid != gid or by_name.pw_dir != home):
        raise SystemExit(f"Container account {username} has a different primary GID or HOME; left unchanged.")

    if lookup(grp.getgrgid, gid) is None:
        if lookup(grp.getgrnam, groupname) is not None:
            raise SystemExit(f"Container group name {groupname} already belongs to a different GID.")
        subprocess.run(["/usr/sbin/groupadd", "--gid", str(gid), "--", groupname], check=True)
    if by_name is None:
        subprocess.run([
            "/usr/sbin/useradd", "--no-create-home", "--no-log-init", "--uid", str(uid),
            "--gid", str(gid), "--home-dir", home, "--shell", "/bin/bash", "--", username,
        ], check=True)

    # 同步附加设备属组（如 /dev/dri 所属 render/video 组），避免 groups/id 报错
    for spec in extra_group_specs:
        raw_gid, _, raw_name = spec.partition(":")
        try:
            extra_gid = int(raw_gid)
        except ValueError:
            continue
        if extra_gid == gid or extra_gid < 0:
            continue
        existing = lookup(grp.getgrgid, extra_gid)
        if existing is None:
            target_name = raw_name or f"dri_{extra_gid}"
            if lookup(grp.getgrnam, target_name) is not None:
                target_name = f"{target_name}_host_{extra_gid}"
            subprocess.run(["/usr/sbin/groupadd", "--gid", str(extra_gid), "--", target_name], check=True)
            resolved_name = target_name
        else:
            resolved_name = existing.gr_name
        subprocess.run(["/usr/sbin/usermod", "-aG", resolved_name, "--", username], check=True)
""")


@dataclass
class RedPrompt:
    text: str
    started: float
    row: int
    column: int
    attribute: int


RED_PROMPTS: dict[str, RedPrompt] = {}


@dataclass(frozen=True)
class Container:
    id: str
    name: str
    status: str
    running: bool
    user: str
    group_add: tuple[str, ...] = ()


@dataclass
class MenuSelection:
    index: int = 0
    offset: int = 0


def inspect_container(container_id: str, image_id: str | None = None) -> Container | None:
    info = json.loads(run_docker("container", "inspect", container_id))[0]
    if image_id is not None and info["Image"] != image_id:
        return None
    state = info["State"]
    group_add = tuple(info.get("HostConfig", {}).get("GroupAdd") or ())
    return Container(
        info["Id"],
        info["Name"].lstrip("/"),
        state["Status"],
        state["Running"] or state.get("Restarting", False) or state.get("Paused", False),
        info["Config"].get("User", ""),
        group_add,
    )


def checked_container(container_id: str, image_id: str | None) -> Container:
    container = inspect_container(container_id, image_id)
    if container is None:
        raise RuntimeError("The container does not belong to the current image. Operation canceled.")
    return container


def find_latest_versioned_archive() -> Path | None:
    """查找 docker/ 目录下版本号最高的 docker-v<N>.tar.gz 镜像归档。"""
    candidates: list[tuple[int, Path]] = []
    if DOCKER_DIR.is_dir():
        for entry in DOCKER_DIR.iterdir():
            if not entry.is_file():
                continue
            match = VERSIONED_ARCHIVE_PATTERN.fullmatch(entry.name)
            if match:
                candidates.append((int(match.group(1)), entry))
    if candidates:
        candidates.sort(key=lambda item: item[0], reverse=True)
        return candidates[0][1]
    legacy = DOCKER_DIR / "docker.tar.gz"
    if legacy.is_file():
        return legacy
    return None


def resolve_image_path(image_path: str | None, version: str | None = None) -> Path:
    if image_path is not None and version is not None:
        raise RuntimeError("Cannot specify both --image and --version at the same time.")
    if version is not None:
        if not VERSION_ARG_PATTERN.fullmatch(version):
            raise RuntimeError(f"Invalid --version '{version}'. Expected format: v<number> (e.g. v1, v2).")
        archive = (DOCKER_DIR / f"docker-{version}.tar.gz").resolve()
        if not archive.is_file():
            raise RuntimeError(f"Image archive for version {version} not found: {archive}")
    elif image_path is not None:
        archive = Path(image_path).expanduser().resolve()
        if not archive.is_file():
            raise RuntimeError(f"Image archive does not exist or is not a regular file: {archive}")
    else:
        latest = find_latest_versioned_archive()
        if latest is None:
            raise RuntimeError(
                "No versioned image archive (docker/docker-v<N>.tar.gz) found.\n"
                "Build and package the image first by running:\n"
                "  ./docker/build.sh --version v1\n"
                "Or specify an existing archive via either option:\n"
                "  1. From the project root, run:\n"
                "     ./docker/run.sh --image <image-file-path>\n"
                "  2. Place docker-v<N>.tar.gz in the docker/ directory, then run:\n"
                "     ./docker/run.sh"
            )
        archive = latest.resolve()
    # Open the file to verify readability instead of relying only on permission bits.
    with archive.open("rb"):
        pass
    return archive


def run_docker(*args: str) -> str:
    try:
        result = subprocess.run(
            ["docker", *args], stdin=subprocess.DEVNULL,
            capture_output=True, text=True, errors="replace",
        )
    except FileNotFoundError as error:
        raise RuntimeError("Docker command not found. Make sure Docker is installed and available in PATH.") from error
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"Docker {' '.join(args[:2])} failed (exit code {result.returncode}):\n{detail}")
    return result.stdout


def load_images(archive: Path) -> dict[str, str]:
    output = run_docker("image", "load", "--input", str(archive))
    images = {}
    for line in output.splitlines():
        if line.startswith("Loaded image: "):
            reference = line[len("Loaded image: "):].strip()
        elif line.startswith("Loaded image ID: "):
            reference = line[len("Loaded image ID: "):].strip()
        else:
            continue
        if not reference:
            raise RuntimeError("The image reference in the Docker load output is empty.")
        image_id = run_docker("image", "inspect", "--format", "{{.Id}}", reference).strip()
        if not image_id:
            raise RuntimeError(f"Unable to retrieve image ID: {reference}")
        images.setdefault(image_id, reference)
    if not images:
        raise RuntimeError("No images found in the Docker load output.")
    return images


def list_containers(image_id: str | None) -> list[Container]:
    containers = []
    container_ids = run_docker("container", "ls", "--all", "--no-trunc", "--quiet").splitlines()
    for container_id in container_ids:
        if not container_id.strip():
            continue
        # When filtering, match exact image IDs; the ancestor filter also includes derived images.
        container = inspect_container(container_id, image_id)
        if container is not None:
            containers.append(container)
    return containers


def set_cursor(visible: bool) -> None:
    try:
        curses.curs_set(int(visible))
    except curses.error:
        pass


def read_key(screen: curses.window) -> int:
    try:
        while True:
            remaining = refresh_red_prompts(screen)
            screen.timeout(max(1, int(remaining * 1000)) if remaining is not None else -1)
            key = screen.getch()
            if key != -1:
                return key
            if remaining is None:
                raise RuntimeError("Terminal input has ended.")
    finally:
        screen.timeout(-1)


def refresh_red_prompts(screen: curses.window) -> float | None:
    cursor = screen.getyx()
    now = time.monotonic()
    remaining = None
    for prompt in RED_PROMPTS.values():
        elapsed = now - prompt.started
        step = int(elapsed / RED_BLINK_INTERVAL)
        render_red_prompt(screen, prompt, step)
        if step < RED_BLINK_STEPS:
            delay = (step + 1) * RED_BLINK_INTERVAL - elapsed
            remaining = delay if remaining is None else min(remaining, delay)
    screen.move(*cursor)
    screen.refresh()
    return remaining


def render_red_prompt(screen: curses.window, prompt: RedPrompt, step: int) -> None:
    visible = step >= RED_BLINK_STEPS or step % 2 == 0
    text = prompt.text if visible else " " * len(prompt.text)
    screen.addnstr(prompt.row, prompt.column, text, len(text), prompt.attribute if visible else curses.A_NORMAL)


def draw_red_prompt(screen: curses.window, slot: str, text: str, row: int, column: int, attribute: int,
                    blink: bool = True, started: float | None = None) -> None:
    if not blink:
        RED_PROMPTS.pop(slot, None)
        screen.addnstr(row, column, text, len(text), attribute)
        return
    previous = RED_PROMPTS.get(slot)
    # Keep the timer during edits or redraws; restart blinking only after the prompt disappears and returns.
    if started is None:
        started = previous.started if previous and previous.text == text else time.monotonic()
    RED_PROMPTS[slot] = RedPrompt(text, started, row, column, attribute)
    step = int((time.monotonic() - started) / RED_BLINK_INTERVAL)
    render_red_prompt(screen, RED_PROMPTS[slot], step)


def pane_layout(width: int) -> tuple[int, int]:
    left_width = max(20, min(28, width // 3)) - 8
    right_x = left_width + 3
    return right_x, width - right_x - 1


def color_attribute(color: int) -> int:
    if curses.has_colors():
        try:
            pair = {curses.COLOR_RED: RED_COLOR_PAIR, curses.COLOR_BLUE: BLUE_COLOR_PAIR,
                    curses.COLOR_GREEN: GREEN_COLOR_PAIR}[color]
            curses.init_pair(pair, color, curses.pair_content(0)[1])
            return curses.color_pair(pair)
        except curses.error:
            pass
    return curses.A_BOLD


def draw_footer(screen: curses.window, hints: str) -> None:
    height, width = screen.getmaxyx()
    screen.move(height - 1, 0)
    screen.clrtoeol()
    screen.addnstr(height - 1, 0, hints, width - 1, curses.A_DIM)


def draw_message(screen: curses.window, message: str, message_error: bool = False,
                 message_blink: bool = True, row: int = RIGHT_CONTENT_ROW, slot: str = "message",
                 message_success: bool = False) -> None:
    _, width = screen.getmaxyx()
    right_x, right_width = pane_layout(width)
    screen.move(row, right_x)
    screen.clrtoeol()
    line = textwrap.shorten(message, width=right_width, placeholder="...")
    if message_error and line:
        draw_red_prompt(screen, slot, line, row, right_x, color_attribute(curses.COLOR_RED), message_blink)
    else:
        RED_PROMPTS.pop(slot, None)
        attribute = color_attribute(curses.COLOR_GREEN) if message_success and line else curses.A_DIM
        screen.addnstr(row, right_x, line, right_width, attribute)


def draw_page(screen: curses.window, image_label: str, title: str, hints: str,
              container_count: int, message: str = "", menu_index: int = 0, menu_active: bool = False,
              confirming: bool = False, message_error: bool = False, message_blink: bool = True,
              message_row: int = RIGHT_CONTENT_ROW) -> bool:
    screen.erase()
    height, width = screen.getmaxyx()
    set_cursor(False)
    if menu_active or menu_index != 1:
        RED_PROMPTS.pop("name_rule", None)
    if menu_active:
        hints = "[Up/Down]: Select  [Enter]: Open  [Esc]: Exit"
        message = message or "Select a menu option."
    if height < 16 or width < 56:
        RED_PROMPTS.clear()
        if height > 1:
            screen.addnstr(0, 0, "Resize terminal (56x16).", max(0, width - 1), curses.A_DIM)
        screen.addnstr(height - 1, 0, hints[hints.rfind("[Esc]"):], max(0, width - 1), curses.A_DIM)
        return False
    count_text = f"Containers: {container_count}"
    image_text = f"Image: {image_label}"
    image_width = width - 1 - len(count_text) - 2
    if len(image_text) > image_width:
        image_text = image_text[:image_width - 3] + "..."
    screen.addnstr(0, 0, image_text, len(image_text), curses.A_DIM)
    screen.addnstr(0, width - 1 - len(count_text), count_text, len(count_text), curses.A_DIM)
    title_attribute = curses.A_BOLD
    if not confirming or menu_index != 2:
        RED_PROMPTS.pop("question", None)
    if confirming:
        title = ("CONFIRM ENTER", "CONFIRM CREATE", "CONFIRM DELETE")[menu_index]
        title_attribute |= color_attribute(curses.COLOR_RED if menu_index == 2 else curses.COLOR_BLUE)
        draw_red_prompt(screen, "title", title, 2, (width - 1 - len(title)) // 2, title_attribute,
                        blink=menu_index == 2)
    else:
        RED_PROMPTS.pop("title", None)
        screen.addnstr(2, 0, title.upper().center(width - 1), width - 1, title_attribute)
    right_x, _ = pane_layout(width)
    left_width = right_x - 3
    for index, label in enumerate(MENU_OPTIONS):
        attribute = curses.A_NORMAL if menu_active else curses.A_DIM
        if index == menu_index:
            attribute = curses.A_REVERSE if menu_active else curses.A_BOLD
            if confirming:
                attribute = curses.A_NORMAL
        screen.addnstr(4 + index, 0, label.ljust(left_width), left_width, attribute)
    draw_message(screen, message, message_error, message_blink, row=message_row)
    draw_footer(screen, hints)
    return True


def confirmation_line(label: str, question: str, width: int) -> str:
    prompt = f"  {question}"
    label_width = width - len(prompt)
    # Truncate long names in the middle, preserving the name suffix and the confirmation prompt on the right.
    if len(label) > label_width:
        left = (label_width - 3) // 2
        right = label_width - 3 - left
        label = label[:left] + "..." + label[-right:]
    return label + prompt


def draw_confirmation(screen: curses.window, row: int, column: int, label: str, question: str, width: int) -> None:
    line = confirmation_line(label, question, width)
    question_offset = len(line) - len(question)
    screen.addnstr(row, column, line[:question_offset], question_offset)
    color = curses.COLOR_RED if question == "Delete?" else curses.COLOR_BLUE
    title_prompt = RED_PROMPTS.get("title")
    draw_red_prompt(screen, "question", question, row, column + question_offset,
                    curses.A_REVERSE | color_attribute(color), blink=question == "Delete?",
                    started=title_prompt.started if title_prompt else None)


def select_option(screen: curses.window, image_label: str, title: str, options: list[str],
                  container_count: int, selection: MenuSelection, message: str = "",
                  escape_label: str = "Back", confirmation: str = "", menu_index: int | None = None,
                  toggle_scope: bool = False) -> int | None:
    selection.index = min(selection.index, max(0, len(options) - 1))
    while True:
        hints = "[Enter]: YES  [Esc]: NO" if confirmation else (
            f"[Up/Down]: Select  [Enter]: Confirm  [Esc]: {escape_label}")
        if toggle_scope and not confirmation:
            hints = f"[Shift+Tab]: Scope  [Up/Down]  [Enter]  [Esc]: {escape_label}"
        menu_active = menu_index is None
        page_message = message or ("No containers." if not options and not menu_active else "")
        ready = draw_page(screen, image_label, title, hints, container_count, page_message,
                          selection.index if menu_active else menu_index, menu_active, confirming=bool(confirmation),
                          message_error=not options and not menu_active and not message, message_blink=False)
        height, width = screen.getmaxyx()
        if ready and not menu_active:
            right_x, right_width = pane_layout(width)
            content_row = RIGHT_CONTENT_ROW + (2 if page_message else 0)
            if not options and message:
                screen.addnstr(content_row, right_x, "No containers.", right_width, color_attribute(curses.COLOR_RED))
            visible_rows = height - content_row - 2
            selection.offset = max(0, min(selection.offset, max(0, len(options) - visible_rows)))
            if selection.index < selection.offset:
                selection.offset = selection.index
            elif selection.index >= selection.offset + visible_rows:
                selection.offset = selection.index - visible_rows + 1
            for index in range(selection.offset, min(len(options), selection.offset + visible_rows)):
                attribute = curses.A_DIM if confirmation else curses.A_NORMAL
                if index == selection.index and not confirmation:
                    attribute = curses.A_REVERSE
                label = options[index]
                if confirmation and index == selection.index:
                    draw_confirmation(screen, index - selection.offset + content_row,
                                      right_x, label, confirmation, right_width)
                else:
                    screen.addnstr(index - selection.offset + content_row,
                                   right_x, label, right_width, attribute)
        screen.refresh()
        key = read_key(screen)
        if key == 27:
            return None
        # A bare Shift produces no input in ordinary terminals; Shift+Tab is reported by curses.
        if ready and toggle_scope and not confirmation and key == curses.KEY_BTAB:
            return TOGGLE_SCOPE
        if ready and options:
            if key == curses.KEY_UP and not confirmation:
                selection.index = max(0, selection.index - 1)
            elif key == curses.KEY_DOWN and not confirmation:
                selection.index = min(len(options) - 1, selection.index + 1)
            elif key in ENTER_KEYS:
                return selection.index


def show_working(screen: curses.window, message: str) -> None:
    set_cursor(False)
    height, width = screen.getmaxyx()
    if height < 16 or width < 56:
        return
    draw_message(screen, message)
    draw_footer(screen, "")
    screen.refresh()


def container_name_exists(name: str) -> bool:
    return name in run_docker("container", "ls", "--all", "--format", "{{.Names}}").splitlines()


def container_name_checks(prefix: str, suffix: str) -> tuple[bool, bool, bool, bool | None]:
    starts_valid = bool(re.fullmatch(r"[a-zA-Z0-9]", suffix[:1]))
    characters_valid = bool(re.fullmatch(r"[a-zA-Z0-9_.-]+", suffix))
    nonempty = bool(suffix)
    unique = not container_name_exists(f"{prefix}-{suffix}") if starts_valid and characters_valid else None
    return nonempty, starts_valid, characters_valid, unique if nonempty else False


def host_identity() -> tuple[int, int]:
    uid, gid = os.getuid(), os.getgid()
    if os.geteuid() == 0:
        uid = int(os.environ.get("SUDO_UID", "0"))
        gid = int(os.environ.get("SUDO_GID", "-1"))
    if uid <= 0 or gid < 0:
        raise RuntimeError("Run this script as a regular host user (sudo from that user is supported), not root.")
    return uid, gid


def detect_host_display() -> str | None:
    """探测宿主机 DISPLAY（兼容抽象 X11 套接字 @/tmp/.X11-unix/X* 与常规 /tmp/.X11-unix/X0）。"""
    display = os.environ.get("DISPLAY", "").strip()
    if display:
        return display
    try:
        unix_sockets = Path("/proc/net/unix").read_text(encoding="utf-8", errors="ignore")
    except OSError:
        unix_sockets = ""
    match = re.search(r"@/tmp/\.X11-unix/X([0-9]+)", unix_sockets)
    if match:
        return f":{match.group(1)}"
    x0 = Path("/tmp/.X11-unix/X0")
    try:
        if x0.exists() and stat.S_ISSOCK(x0.stat().st_mode):
            return ":0"
    except OSError:
        pass
    return None


def allow_docker_x11(display: str) -> None:
    """尽力放行本地 Docker 容器的 X11 连接权限。"""
    xhost = shutil.which("xhost")
    if not xhost:
        return
    env = os.environ.copy()
    env["DISPLAY"] = display
    try:
        subprocess.run(
            [xhost, "+local:docker"],
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
    except OSError:
        pass


def detect_gpu_docker_args() -> list[str]:
    """检测宿主机 OpenGL / GPU 驱动形态，保留 NVIDIA / Mesa / DRI 渲染与回退逻辑。

    - 宿主机是 NVIDIA 闭源驱动且 Docker 已装 nvidia-container-toolkit：透传 --gpus all 启用硬件加速；
    - 宿主机是 NVIDIA 闭源驱动但未装 nvidia-container-toolkit：不挂载 /dev/dri（避免 Mesa nouveau 报错），
      自动设置 LIBGL_ALWAYS_SOFTWARE=1 回退 Mesa llvmpipe 软件 OpenGL；
    - 宿主机是 Intel/AMD 核显或开源驱动：挂载 /dev/dri 并附加设备属组 GID；
    - 无 /dev/dri：自动设置 LIBGL_ALWAYS_SOFTWARE=1。
    """
    has_nvidia_host = False
    nvidia_smi = shutil.which("nvidia-smi")
    if nvidia_smi:
        try:
            probe = subprocess.run(
                [nvidia_smi],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                check=False,
            )
            has_nvidia_host = probe.returncode == 0
        except OSError:
            has_nvidia_host = False

    has_nvidia_docker = False
    if has_nvidia_host:
        try:
            runtimes = run_docker("info", "--format", "{{.Runtimes}}")
            has_nvidia_docker = "nvidia" in runtimes
        except RuntimeError:
            has_nvidia_docker = False

    if has_nvidia_docker:
        return ["--gpus", "all", "--env", "NVIDIA_DRIVER_CAPABILITIES=all"]
    if has_nvidia_host:
        return ["--env", "LIBGL_ALWAYS_SOFTWARE=1"]

    dri_dir = Path("/dev/dri")
    if dri_dir.is_dir():
        args = ["--device", "/dev/dri:/dev/dri"]
        gids: set[int] = set()
        try:
            for entry in dri_dir.iterdir():
                try:
                    gids.add(entry.stat().st_gid)
                except OSError:
                    continue
        except OSError:
            pass
        for gid in sorted(gids):
            args.extend(["--group-add", str(gid)])
        return args

    return ["--env", "LIBGL_ALWAYS_SOFTWARE=1"]


def resolve_extra_group_specs(group_add: tuple[str, ...]) -> list[str]:
    """将容器 HostConfig.GroupAdd 中的数值 GID 解析为 gid:group_name 供容器内同步属组。"""
    specs: list[str] = []
    seen: set[int] = set()
    for raw in group_add:
        try:
            gid = int(raw)
        except ValueError:
            continue
        if gid in seen or gid < 0:
            continue
        seen.add(gid)
        try:
            name = grp.getgrgid(gid).gr_name
        except KeyError:
            name = f"dri_{gid}"
        specs.append(f"{gid}:{name}")
    return specs


def create_container(name: str, image_id: str) -> None:
    uid, gid = host_identity()
    user = pwd.getpwuid(uid)
    container_home = f"/tmp/robot-replay-home-{uid}"
    runtime_dir = f"/tmp/robot-replay-runtime-{uid}"
    log_dir = PROJECT_ROOT / "COPY_LOG_HERE"
    try:
        log_dir.mkdir()
    except FileExistsError:
        if not log_dir.is_dir():
            raise
    else:
        # sudo must not leave a new shared log directory owned by root either.
        if os.geteuid() == 0:
            os.chown(log_dir, uid, gid)

    args = [
        "create", "--interactive", "--tty",
        "--name", name,
        "--hostname", "robot-replay-dev",
        "--user", f"{uid}:{gid}",
        "--env", f"HOME={container_home}",
        "--env", f"USER={user.pw_name}",
        "--env", f"LOGNAME={user.pw_name}",
        "--env", f"XDG_CONFIG_HOME={container_home}/.config",
        "--env", f"XDG_CACHE_HOME={container_home}/.cache",
        "--env", f"XDG_RUNTIME_DIR={runtime_dir}",
        "--env", "ROBOT_REPLAY_SHARED_LOG_DIR=/workspace/COPY_LOG_HERE",
        # 静音与渲染稳定环境变量：关闭无关 GTK/AT-SPI/D-Bus 告警，避免 Qt X11 MIT-SHM 黑屏/花屏
        "--env", "QT_X11_NO_MITSHM=1",
        "--env", "GSETTINGS_BACKEND=memory",
        "--env", "NO_AT_BRIDGE=1",
        "--env", "GTK_MODULES=",
        "--env", "QT_LOGGING_RULES=qt.qpa.theme.dbus.warning=false",
        "--network", "host",
        "--ipc", "host",
        "--mount", "type=bind,source=/etc/localtime,target=/etc/localtime,readonly",
        "--mount", f"type=bind,source={PROJECT_ROOT},target=/workspace/robot_replay",
        "--mount", f"type=bind,source={log_dir},target=/workspace/COPY_LOG_HERE",
        "--workdir", "/workspace/robot_replay",
    ]

    display = detect_host_display()
    if display:
        allow_docker_x11(display)
        args.extend(["--env", f"DISPLAY={display}"])
        if Path("/tmp/.X11-unix").is_dir():
            args.extend(["--mount", "type=bind,source=/tmp/.X11-unix,target=/tmp/.X11-unix"])
        xauthority = Path(os.environ.get("XAUTHORITY") or str(Path(user.pw_dir) / ".Xauthority"))
        if xauthority.is_file() and os.access(xauthority, os.R_OK):
            args.extend([
                "--env", "XAUTHORITY=/tmp/robot-replay.Xauthority",
                "--mount", f"type=bind,source={xauthority.resolve()},target=/tmp/robot-replay.Xauthority,readonly",
            ])

    args.extend(detect_gpu_docker_args())

    # Keep the ordinary-user container alive while account setup and interactive shells run via exec.
    run_docker(*args, image_id, "/bin/sleep", "infinity")


def new_container_page(screen: curses.window, image_id: str, image_label: str, container_count: int) -> str:
    prefix = os.environ.get("ROBOT_REPLAY_DOCKER_CONTAINER") or "robot-replay-dev"
    if not NAME_PATTERN.fullmatch(prefix):
        raise RuntimeError(f"Invalid container name prefix: {prefix}")
    suffix = ""
    name_checks = container_name_checks(prefix, suffix)
    confirming = False
    while True:
        hints = "[Enter]: YES  [Esc]: NO" if confirming else "[Enter]: Confirm  [Esc]: Back"
        ready = draw_page(screen, image_label, "New Container", hints, container_count,
                          menu_index=1, confirming=confirming)
        if ready:
            _, width = screen.getmaxyx()
            right_x, right_width = pane_layout(width)
            draw_message(screen, "RULE of container name:", row=RIGHT_CONTENT_ROW + 2)
            for index, (rule, valid) in enumerate(zip(NAME_RULES, name_checks)):
                draw_message(screen, rule, message_error=valid is False, message_success=valid is True,
                             message_blink=False, row=RIGHT_CONTENT_ROW + 3 + index, slot="name_rule")
            name = f"{prefix}-{suffix}"
            if confirming:
                draw_confirmation(screen, RIGHT_CONTENT_ROW, right_x, name, "Create?", right_width)
            else:
                visible_name = name[-(right_width - 1):]
                screen.addstr(RIGHT_CONTENT_ROW, right_x, visible_name)
                visible_prefix_length = max(0, len(visible_name) - len(suffix))
                if visible_prefix_length:
                    screen.addnstr(RIGHT_CONTENT_ROW, right_x, visible_name, visible_prefix_length, curses.A_DIM)
                screen.move(RIGHT_CONTENT_ROW, right_x + len(visible_name))
                set_cursor(True)
        screen.refresh()
        key = read_key(screen)
        if key == 27:
            if confirming:
                confirming = False
                continue
            set_cursor(False)
            return ""
        if not ready:
            continue
        if not confirming and (key in (curses.KEY_BACKSPACE, 127, 8) or 32 <= key <= 126):
            updated_suffix = suffix[:-1] if key in (curses.KEY_BACKSPACE, 127, 8) else suffix + chr(key)
            if updated_suffix != suffix:
                suffix = updated_suffix
                name_checks = container_name_checks(prefix, suffix)
        elif key in ENTER_KEYS:
            if not confirming:
                name_checks = container_name_checks(prefix, suffix)
                if not all(name_checks):
                    continue
                confirming = True
                continue
            # Recheck global names; Docker create performs the final atomic uniqueness check.
            if container_name_exists(name):
                name_checks = (*name_checks[:3], False)
                confirming = False
                continue
            show_working(screen, "Creating container...")
            try:
                create_container(name, image_id)
            except RuntimeError:
                if container_name_exists(name):
                    name_checks = (*name_checks[:3], False)
                    confirming = False
                    continue
                raise
            return f"Created: {name}"


def container_page(screen: curses.window, image_id: str, image_label: str, remove: bool) -> str | None:
    selection = MenuSelection()
    message = ""
    show_all = False
    while True:
        scope_image_id = None if remove and show_all else image_id
        containers = list_containers(scope_image_id)
        title = "Remove Container" if remove else "Start Container"
        if remove:
            title += " - All Images" if show_all else " - Current Image"
        menu_index = 2 if remove else 0
        options = [f"{item.name} [{item.status}]" for item in containers]
        selected_index = select_option(screen, image_label, title, options, len(containers), selection,
                                       message, menu_index=menu_index, toggle_scope=remove)
        if selected_index is None:
            return None
        if selected_index == TOGGLE_SCOPE:
            show_all = not show_all
            selection = MenuSelection()
            message = ""
            continue
        target = checked_container(containers[selected_index].id, scope_image_id)
        while True:
            action = "Delete?" if remove else "Enter?"
            warning = "Container is active: it will be stopped and removed." if remove and target.running else ""
            options[selected_index] = f"{target.name} [{target.status}]"
            if select_option(screen, image_label, title, options, len(containers), selection,
                             warning, confirmation=action, menu_index=menu_index) is None:
                break
            current = checked_container(target.id, scope_image_id)
            # Reconfirm if a stopped container becomes active; do not expand the scope of the confirmed deletion.
            if remove and current.running and not target.running:
                target = current
                continue
            if not remove:
                return current.id
            show_working(screen, "Removing container...")
            if current.running:
                run_docker("container", "stop", current.id)
            run_docker("container", "rm", current.id)
            message = f"Removed: {current.name}"
            break


def home_page(screen: curses.window, image_id: str, image_label: str) -> str | None:
    selection = MenuSelection()
    message = ""
    while True:
        container_count = len(list_containers(image_id))
        choice = select_option(screen, image_label, "Menu", MENU_OPTIONS,
                               container_count, selection, message, escape_label="Exit")
        if choice is None:
            return None
        if choice == 1:
            message = new_container_page(screen, image_id, image_label, container_count)
        else:
            container_id = container_page(screen, image_id, image_label, remove=choice == 2)
            if container_id is not None:
                return container_id
            message = ""


def start_container(container_id: str) -> None:
    container = inspect_container(container_id)
    if container is None:
        raise RuntimeError(f"Container not found: {container_id}")
    uid, gid = host_identity()
    # docker start cannot override Config.User; reject legacy root containers.
    if container.user != f"{uid}:{gid}":
        raise RuntimeError(
            f"Container {container.name} does not use the current host UID:GID ({uid}:{gid}).\n"
            "Preserve any files stored only inside it, then use New Container to create a matching container.\n"
            "Existing host file ownership must be repaired separately.")
    display = detect_host_display()
    if display:
        allow_docker_x11(display)
    if not container.running:
        run_docker("start", container.id)
    user = pwd.getpwuid(uid)
    container_home = f"/tmp/robot-replay-home-{uid}"
    runtime_dir = f"/tmp/robot-replay-runtime-{uid}"
    extra_group_specs = resolve_extra_group_specs(container.group_add)
    # Numeric --user alone has no passwd entry. Repair existing numeric-user containers as well.
    run_docker(
        "exec", "--user", "0:0", "--workdir", "/", container.id,
        "/usr/bin/python3", "-I", "-c", CONTAINER_USER_SETUP,
        str(uid), str(gid), user.pw_name, grp.getgrgid(gid).gr_name, container_home,
        *extra_group_specs,
    )
    # Run interactive Docker commands only after curses.wrapper returns and restores the terminal.
    os.execvp("docker", [
        "docker", "exec", "--interactive", "--tty",
        "--user", f"{uid}:{gid}",
        "--env", f"HOME={container_home}",
        "--env", f"USER={user.pw_name}",
        "--env", f"LOGNAME={user.pw_name}",
        "--env", f"XDG_CONFIG_HOME={container_home}/.config",
        "--env", f"XDG_CACHE_HOME={container_home}/.cache",
        "--env", f"XDG_RUNTIME_DIR={runtime_dir}",
        container.id,
        *CONTAINER_SHELL,
    ])


def startup(screen: curses.window, archive: Path) -> str | None:
    RED_PROMPTS.clear()
    screen.keypad(True)
    curses.set_escdelay(25)
    if curses.has_colors():
        try:
            # Use terminal theme colors to avoid a black text background that differs from the cleared screen.
            curses.use_default_colors()
        except curses.error:
            pass
    screen.bkgd(" ", curses.A_NORMAL)
    set_cursor(False)
    screen.erase()
    _, width = screen.getmaxyx()
    # Leave the last column unused to support terminals with only one row.
    screen.addnstr(0, 0, "Loading...", max(0, width - 1))
    screen.refresh()
    images = load_images(archive)
    if len(images) != 1:
        raise RuntimeError(
            "The archive contains multiple distinct images. "
            "Only containers from one image are supported; use a single-image archive.")
    image_id, image_label = next(iter(images.items()))
    return home_page(screen, image_id, image_label)


def exit_on_signal(signum: int, _frame: object) -> None:
    # Unwind the wrapper with an exception so termination signals also restore the terminal.
    raise SystemExit(128 + signum)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Load a Docker image and start, create, or remove containers using a curses interface.")
    parser.add_argument(
        "--image", metavar="PATH",
        help="Absolute image archive path or path relative to the current working directory; "
             "defaults to the highest-version docker/docker-v<N>.tar.gz in the project root.",
    )
    parser.add_argument(
        "--version", metavar="vN",
        help="Select a specific versioned archive docker/docker-<vN>.tar.gz (e.g. v1, v2).",
    )
    args = parser.parse_args()
    try:
        host_identity()
        archive = resolve_image_path(args.image, args.version)
        if not sys.stdin.isatty() or not sys.stdout.isatty():
            raise RuntimeError("Run this curses script in an interactive terminal.")
        for signum in (signal.SIGTERM, signal.SIGHUP):
            signal.signal(signum, exit_on_signal)
        container_id = curses.wrapper(startup, archive)
        if container_id is not None:
            start_container(container_id)
    except KeyboardInterrupt:
        print("\nExited.", file=sys.stderr)
        return 130
    except (OSError, RuntimeError, curses.error, ValueError, KeyError, IndexError, TypeError) as error:
        print(f"[ERROR] {error}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
