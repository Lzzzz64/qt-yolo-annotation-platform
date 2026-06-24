import argparse
import json
import shutil
from pathlib import Path


IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".bmp", ".webp"}


# 参数解析和通用日志
# 解析 Qt 传入的推理参数。
def parse_args():
    parser = argparse.ArgumentParser(description="Qt detection helper")
    parser.add_argument("--model", required=True, help="Model path")
    parser.add_argument("--source", required=True, help="Image file or folder path")
    parser.add_argument("--output", default="", help="Optional output image path or folder path")
    return parser.parse_args()


# 立即输出日志，供 Qt 实时显示。
def log(message: str) -> None:
    print(message, flush=True)


# 输入图片收集和模拟推理结果
# 根据输入路径收集待检测图片。
def iter_image_paths(source: Path) -> list[Path]:
    if source.is_file():
        return [source]
    return sorted(path for path in source.iterdir() if path.is_file() and path.suffix.lower() in IMAGE_EXTENSIONS)


# 在缺少 ultralytics 时生成模拟检测框。
def fake_result(image_path: Path):
    return [
        {
            "class_index": 0,
            "class_name": "demo",
            "confidence": 0.88,
            "x1": 40,
            "y1": 40,
            "x2": 220,
            "y2": 220,
        }
    ]


# 推理结果图片导出
# 绘制检测框并保存结果图片。
def export_image(source_path: Path, target_path: Path, boxes: list[dict]) -> str:
    try:
        from PIL import Image, ImageDraw

        image = Image.open(source_path).convert("RGB")
        draw = ImageDraw.Draw(image)
        for box in boxes:
            draw.rectangle((box["x1"], box["y1"], box["x2"], box["y2"]), outline=(255, 0, 0), width=3)
            label = f'{box["class_name"]} {box["confidence"]:.2f}'
            draw.text((box["x1"], max(0, box["y1"] - 14)), label, fill=(255, 0, 0))
        target_path.parent.mkdir(parents=True, exist_ok=True)
        image.save(target_path)
        return str(target_path)
    except Exception:
        target_path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source_path, target_path)
        return str(target_path)


# 根据单图或文件夹输入计算输出图片路径。
def resolve_output_path(source_path: Path, source_root: Path, output_path: Path | None, source_is_dir: bool) -> Path | None:
    if output_path is None:
        return None
    if source_is_dir:
        relative = source_path.relative_to(source_root)
        return output_path / relative.name
    if output_path.exists() and output_path.is_dir():
        return output_path / source_path.name
    if output_path.suffix:
        return output_path
    return output_path / source_path.name


# Ultralytics 结果转 Qt 可解析的 JSON 字段
# 将 ultralytics 检测结果转换为字典列表。
def load_boxes_from_result(result) -> list[dict]:
    boxes = []
    names = result.names
    for box in result.boxes:
        cls_idx = int(box.cls[0].item())
        conf = float(box.conf[0].item())
        xyxy = box.xyxy[0].tolist()
        class_name = str(names.get(cls_idx, cls_idx)) if isinstance(names, dict) else str(names[cls_idx])
        boxes.append(
            {
                "class_index": cls_idx,
                "class_name": class_name,
                "confidence": conf,
                "x1": int(xyxy[0]),
                "y1": int(xyxy[1]),
                "x2": int(xyxy[2]),
                "y2": int(xyxy[3]),
            }
        )
    return boxes


# 脚本入口：加载模型、执行推理并输出 DETECTION_RESULT
# 推理脚本主流程。
def main():
    args = parse_args()
    model_path = Path(args.model)
    source_path = Path(args.source)
    output_path = Path(args.output) if args.output else None

    if not model_path.exists():
        raise SystemExit(f"未找到模型文件：{model_path}")
    if not source_path.exists():
        raise SystemExit(f"未找到输入路径：{source_path}")

    image_paths = iter_image_paths(source_path)
    if not image_paths:
        raise SystemExit(f"未找到可检测的图片：{source_path}")

    source_is_dir = source_path.is_dir()
    if source_is_dir and output_path is not None and output_path.exists() and output_path.is_file():
        raise SystemExit(f"文件夹检测导出必须是文件夹：{output_path}")

    try:
        from ultralytics import YOLO  # type: ignore

        log(f"加载模型：{model_path}")
        model = YOLO(str(model_path))
        predict_args = {"source": str(source_path), "verbose": False, "save": False}
        if model_path.suffix.lower() == ".onnx":
            # ONNX Runtime quantized models in this project use the CPU provider.
            # Passing the device explicitly also avoids Ultralytics requesting an
            # unavailable CUDAExecutionProvider before falling back to CPU.
            predict_args["device"] = "cpu"
        model_results = model.predict(**predict_args)
        result_map = {str(Path(result.path)): result for result in model_results}
        using_mock = False
    except ModuleNotFoundError as exc:
        log(f"未检测到 ultralytics，切换到模拟检测：{exc}")
        result_map = {}
        using_mock = True

    items = []
    total_boxes = 0
    for image_file in image_paths:
        log(f"开始检测：{image_file}")
        if using_mock:
            boxes = fake_result(image_file)
        else:
            result = result_map.get(str(image_file))
            if result is None:
                boxes = []
            else:
                boxes = load_boxes_from_result(result)

        export_target = resolve_output_path(image_file, source_path if source_is_dir else image_file.parent, output_path, source_is_dir)
        exported_to = ""
        if export_target is not None:
            exported_to = export_image(image_file, export_target, boxes)

        items.append(
            {
                "image": str(image_file),
                "boxes": boxes,
                "exported_to": exported_to,
            }
        )
        total_boxes += len(boxes)
        log(f"检测完成：{image_file}，目标数：{len(boxes)}")

    summary = {
        "source": str(source_path),
        "output": str(output_path) if output_path is not None else "",
        "items": items,
        "box_count": total_boxes,
    }
    if len(items) == 1:
        summary["image"] = items[0]["image"]
        summary["boxes"] = items[0]["boxes"]

    print("DETECTION_RESULT=" + json.dumps(summary, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
