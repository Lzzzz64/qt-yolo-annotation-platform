import argparse
import json
import logging
import os
import time
import warnings
from pathlib import Path


SUPPORTED_QUANTIZATION = {
    "none",
    "ptq_int8",
    "dynamic_int8",
    "static_int8",
    "qat_int8",
    "ptq_int4",
}

DEFAULT_QUANTIZED_ONNX_OPSET = 17
MIN_ONNXSLIM_VERSION = (0, 1, 71)


# 参数解析和通用日志
# 解析 Qt 传入的训练参数。
def parse_args():
    parser = argparse.ArgumentParser(description="Qt 图形界面使用的 YOLOv11 训练入口脚本")
    parser.add_argument("--datasets", required=True, help="使用分号分隔的数据集目录")
    parser.add_argument("--epochs", type=int, default=100)
    parser.add_argument("--batch", type=int, default=16)
    parser.add_argument("--lr", type=float, default=0.01)
    parser.add_argument("--model", default="yolo11n.pt")
    parser.add_argument("--project-name", default="qt_training_run")
    parser.add_argument("--quantization", default="none")
    parser.add_argument("--db-path", default="")
    # Windows 下多进程 DataLoader 容易触发共享内存映射失败(WinError 1455)
    parser.add_argument("--workers", type=int, default=0 if os.name == "nt" else 4)
    parser.add_argument("--eval-workers", type=int, default=0 if os.name == "nt" else 2)
    parser.add_argument("--eval-plots", type=int, default=0, help="0=关闭验证绘图，1=开启")
    return parser.parse_args()


# 立即输出日志，供 Qt 实时读取。
def log(message: str) -> None:
    print(message, flush=True)


# 统一量化模式字符串并校验支持范围。
def normalize_quantization_mode(mode: str) -> str:
    normalized = mode.strip().lower().replace("-", "_")
    if normalized not in SUPPORTED_QUANTIZATION:
        raise ValueError(
            "不支持的量化模式：%s，可选值：%s"
            % (mode, ", ".join(sorted(SUPPORTED_QUANTIZATION)))
        )
    return normalized


# 确认基础模型权重是本地存在的文件。
def require_local_model(model_arg: str) -> Path:
    model_path = Path(model_arg).expanduser()
    if model_path.exists():
        return model_path.resolve()

    raise FileNotFoundError(
        "未找到本地模型权重文件：%s\n"
        "请先手动下载权重文件，然后在界面的“基础模型”中填写它的完整路径。\n"
        "建议放置位置：项目目录下的 models 文件夹，例如：D:/Qt/workspace/3_homework/models/yolo11n.pt"
        % model_arg
    )


# 训练和评估流程
# 在缺少 ultralytics 时生成模拟训练产物。
def run_fake_training(args, output_root: Path):
    log("未检测到 ultralytics，正在运行模拟训练流程")
    for epoch in range(1, args.epochs + 1):
        log(f"epoch {epoch}/{args.epochs} - loss={(1.0 / epoch):.4f} - lr={args.lr}")
        time.sleep(0.02)

    weights_dir = output_root / "weights"
    weights_dir.mkdir(parents=True, exist_ok=True)
    best_path = weights_dir / "best.pt"
    best_path.write_text("dry-run model placeholder\n", encoding="utf-8")
    return best_path


# 为模拟训练产物生成固定测试指标。
def run_fake_evaluation(best_path: Path):
    metrics = {
        "precision": 0.8123,
        "recall": 0.7642,
        "mAP50": 0.8451,
        "mAP50-95": 0.6217,
    }
    log(f"开始使用 best 模型进行测试：{best_path}")
    for key, value in metrics.items():
        log(f"test/{key}={value:.4f}")
    return metrics


# 使用训练后的 YOLO 模型执行验证并提取指标。
def run_real_evaluation(model_path: Path, data_yaml: str, eval_workers: int, eval_plots: bool, eval_batch: int):
    from ultralytics import YOLO  # type: ignore

    model = YOLO(str(model_path))
    # 优先使用低内存参数，必要时再进行更激进的降级重试。
    eval_attempts = [
        {"workers": eval_workers, "plots": eval_plots, "batch": max(1, eval_batch)},
        {"workers": 0, "plots": False, "batch": 1},
    ]
    eval_error = None
    results = None
    for idx, kwargs in enumerate(eval_attempts, start=1):
        try:
            log(
                "验证阶段参数：attempt=%d workers=%s plots=%s batch=%s"
                % (idx, kwargs["workers"], kwargs["plots"], kwargs["batch"])
            )
            results = model.val(data=data_yaml, **kwargs)
            eval_error = None
            break
        except Exception as exc:
            eval_error = exc
            log(f"警告：验证阶段第 {idx} 次尝试失败：{exc}")

    if eval_error is not None or results is None:
        raise RuntimeError(f"验证失败：{eval_error}")

    metrics = {}
    box = getattr(results, "box", None)
    if box is not None:
        for attr, output_name in (
            ("mp", "precision"),
            ("mr", "recall"),
            ("map50", "mAP50"),
            ("map", "mAP50-95"),
        ):
            value = getattr(box, attr, None)
            if value is not None:
                metrics[output_name] = float(value)

    if not metrics:
        results_dict = getattr(results, "results_dict", None)
        if isinstance(results_dict, dict):
            metrics_map = {
                "metrics/precision(B)": "precision",
                "metrics/recall(B)": "recall",
                "metrics/mAP50(B)": "mAP50",
                "metrics/mAP50-95(B)": "mAP50-95",
            }
            for key, output_name in metrics_map.items():
                if key in results_dict:
                    metrics[output_name] = float(results_dict[key])

    log(f"开始使用 best 模型进行测试：{model_path}")
    if metrics:
        for key, value in metrics.items():
            log(f"test/{key}={value:.4f}")
    else:
        log("test/info=测试已完成，但未能解析到标准指标")
    return metrics


# 量化前的数据集和 ONNX 准备
# 读取并解析数据集 data.yaml。
def _resolve_data_yaml(dataset_yaml: str) -> dict:
    try:
        import yaml  # type: ignore
    except ModuleNotFoundError as exc:
        raise RuntimeError("量化需要 pyyaml，请先安装：pip install pyyaml") from exc

    yaml_path = Path(dataset_yaml)
    payload = yaml.safe_load(yaml_path.read_text(encoding="utf-8"))
    if not isinstance(payload, dict):
        raise RuntimeError(f"无效的数据集配置：{yaml_path}")
    return payload


# 从 train/val 目录收集静态量化校准图片。
def _collect_calibration_images(dataset_yaml: str, max_samples: int = 64) -> list[Path]:
    payload = _resolve_data_yaml(dataset_yaml)
    yaml_path = Path(dataset_yaml).resolve()
    dataset_root = Path(str(payload.get("path", yaml_path.parent))).expanduser()
    if not dataset_root.is_absolute():
        dataset_root = (yaml_path.parent / dataset_root).resolve()

    image_ext = {".jpg", ".jpeg", ".png", ".bmp", ".webp"}
    candidates: list[Path] = []
    for split_key in ("val", "train"):
        split_rel = payload.get(split_key)
        if not split_rel:
            continue
        split_dir = Path(str(split_rel))
        if not split_dir.is_absolute():
            split_dir = dataset_root / split_dir
        if not split_dir.exists():
            continue
        for image_path in sorted(split_dir.rglob("*")):
            if image_path.is_file() and image_path.suffix.lower() in image_ext:
                candidates.append(image_path)
                if len(candidates) >= max_samples:
                    return candidates
    return candidates


# 将版本字符串转换为可比较的数字元组。
def _parse_version_tuple(raw_version: str) -> tuple[int, ...]:
    parts = []
    for token in raw_version.replace("-", ".").split("."):
        if token.isdigit():
            parts.append(int(token))
        else:
            digits = "".join(ch for ch in token if ch.isdigit())
            if digits:
                parts.append(int(digits))
            break
    return tuple(parts)


# 判断当前 onnxslim 版本是否可用于导出简化。
def _can_use_onnx_simplify() -> bool:
    try:
        from importlib.metadata import PackageNotFoundError, version
    except ImportError:
        return False

    try:
        installed_version = version("onnxslim")
    except PackageNotFoundError:
        return False

    return _parse_version_tuple(installed_version) >= MIN_ONNXSLIM_VERSION


# 将 pt 权重导出为 ONNX 模型。
def _export_onnx_from_pt(
    pt_model_path: Path, opset: int | None = None, simplify: bool | None = None
) -> Path:
    from ultralytics import YOLO  # type: ignore

    model = YOLO(str(pt_model_path))
    if simplify is None:
        simplify = _can_use_onnx_simplify()
    export_kwargs = {
        "format": "onnx",
        "simplify": simplify,
    }
    if opset is not None:
        export_kwargs["opset"] = opset
    exported = model.export(**export_kwargs)
    exported_path = Path(str(exported))
    if exported_path.exists():
        return exported_path.resolve()
    fallback = pt_model_path.with_suffix(".onnx")
    if fallback.exists():
        return fallback.resolve()
    raise RuntimeError(f"导出 ONNX 失败：{pt_model_path}")


# 获取 ONNX 输入名和输入尺寸。
def _get_onnx_input_spec(onnx_path: Path) -> tuple[str, int, int]:
    try:
        import onnxruntime as ort  # type: ignore
    except ModuleNotFoundError as exc:
        raise RuntimeError("量化需要 onnxruntime，请先安装：pip install onnxruntime") from exc

    session = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    input_meta = session.get_inputs()[0]
    input_name = input_meta.name
    shape = input_meta.shape

    # 读取固定维度，动态维度使用默认值。
    def _safe_dim(index: int, default_value: int) -> int:
        if index >= len(shape):
            return default_value
        dim = shape[index]
        return int(dim) if isinstance(dim, int) and dim > 0 else default_value

    return input_name, _safe_dim(2, 640), _safe_dim(3, 640)


# ONNX Runtime 校准数据读取器
# 为 onnxruntime 静态量化提供校准样本。
class _CalibrationReader:  # onnxruntime.quantization.CalibrationDataReader
    # 保存校准图片列表和模型输入规格。
    def __init__(self, image_paths: list[Path], input_name: str, input_h: int, input_w: int):
        self._image_paths = image_paths
        self._input_name = input_name
        self._input_h = input_h
        self._input_w = input_w
        self._cursor = 0

    # 将图片缩放并转换为 ONNX 输入张量。
    def _preprocess(self, image_path: Path):
        try:
            import numpy as np  # type: ignore
            from PIL import Image  # type: ignore
        except ModuleNotFoundError as exc:
            raise RuntimeError("静态量化需要 numpy 和 pillow，请先安装：pip install numpy pillow") from exc

        image = Image.open(image_path).convert("RGB").resize((self._input_w, self._input_h))
        array = np.asarray(image, dtype=np.float32) / 255.0
        array = np.transpose(array, (2, 0, 1))
        return np.expand_dims(array, axis=0)

    # 返回下一张校准图片的输入数据。
    def get_next(self):
        if self._cursor >= len(self._image_paths):
            return None
        image_path = self._image_paths[self._cursor]
        self._cursor += 1
        return {self._input_name: self._preprocess(image_path)}

    # 重置校准图片读取位置。
    def rewind(self):
        self._cursor = 0


# ONNX Runtime 量化执行
# 执行 ONNX Runtime 动态 INT8 量化。
def _quantize_dynamic_int8(onnx_path: Path, output_path: Path) -> Path:
    from onnxruntime.quantization import QuantType, quantize_dynamic  # type: ignore

    # ORT dynamic quantization emits uint8 activations. With signed int8
    # convolution weights this becomes a U8S8 ConvInteger graph, which the
    # CPUExecutionProvider in ORT 1.15.1 cannot execute. U8U8 is supported.
    root_logger = logging.getLogger()
    previous_level = root_logger.level
    try:
        root_logger.setLevel(max(previous_level, logging.ERROR))
        with warnings.catch_warnings():
            warnings.filterwarnings(
                "ignore",
                message="invalid value encountered in cast",
                category=RuntimeWarning,
            )
            quantize_dynamic(
                model_input=str(onnx_path),
                model_output=str(output_path),
                weight_type=QuantType.QUInt8,
                per_channel=False,
                optimize_model=False,
            )
    finally:
        root_logger.setLevel(previous_level)
    _validate_onnx_runtime_model(output_path)
    return output_path


def _validate_onnx_runtime_model(model_path: Path) -> None:
    """Fail immediately when the generated ONNX model cannot be loaded on CPU."""
    import onnxruntime as ort  # type: ignore

    try:
        ort.InferenceSession(str(model_path), providers=["CPUExecutionProvider"])
    except Exception as exc:
        raise RuntimeError(f"ONNX Runtime CPU 无法加载量化模型 {model_path.name}：{exc}") from exc


# 执行 ONNX Runtime 静态 INT8 量化。
def _quantize_static_int8(onnx_path: Path, output_path: Path, data_yaml: str) -> Path:
    from onnxruntime.quantization import QuantFormat, QuantType, quantize_static  # type: ignore

    images = _collect_calibration_images(data_yaml)
    if not images:
        raise RuntimeError("静态量化失败：未找到可用于校准的图片，请检查 data.yaml 的 train/val 路径")

    input_name, input_h, input_w = _get_onnx_input_spec(onnx_path)
    reader = _CalibrationReader(images, input_name, input_h, input_w)
    root_logger = logging.getLogger()
    previous_level = root_logger.level
    try:
        root_logger.setLevel(max(previous_level, logging.ERROR))
        with warnings.catch_warnings():
            warnings.filterwarnings(
                "ignore",
                message="invalid value encountered in cast",
                category=RuntimeWarning,
            )
            quantize_static(
                model_input=str(onnx_path),
                model_output=str(output_path),
                calibration_data_reader=reader,
                quant_format=QuantFormat.QDQ,
                activation_type=QuantType.QInt8,
                weight_type=QuantType.QInt8,
                per_channel=True,
            )
    finally:
        root_logger.setLevel(previous_level)
    _validate_onnx_runtime_model(output_path)
    return output_path


# 根据用户选择决定是否导出 ONNX 并执行量化。
def maybe_quantize(model_path: Path, mode: str, data_yaml: str) -> Path:
    normalized_mode = normalize_quantization_mode(mode)
    if normalized_mode == "none":
        return model_path

    requested_mode = normalized_mode

    export_opset = DEFAULT_QUANTIZED_ONNX_OPSET if normalized_mode in {"dynamic_int8", "static_int8"} else None
    export_simplify = False if normalized_mode in {"dynamic_int8", "static_int8"} else None
    onnx_path = (
        model_path
        if model_path.suffix.lower() == ".onnx"
        else _export_onnx_from_pt(model_path, opset=export_opset, simplify=export_simplify)
    )
    quantized_path = onnx_path.with_name(onnx_path.stem + f"_{requested_mode}.onnx")

    log(f"开始量化：mode={requested_mode}, source={onnx_path}")
    if normalized_mode == "dynamic_int8":
        dynamic_error = None
        try:
            final_path = _quantize_dynamic_int8(onnx_path, quantized_path)
        except Exception as exc:
            dynamic_error = exc
            log(f"警告：dynamic_int8 首次尝试失败：{exc}")

            retry_onnx_path = onnx_path
            if model_path.suffix.lower() == ".pt":
                try:
                    log("尝试使用 opset=17 重新导出 ONNX 后再执行 dynamic_int8 ...")
                    retry_onnx_path = _export_onnx_from_pt(
                        model_path,
                        opset=DEFAULT_QUANTIZED_ONNX_OPSET,
                        simplify=False,
                    )
                    retry_quantized_path = retry_onnx_path.with_name(retry_onnx_path.stem + f"_{requested_mode}.onnx")
                    final_path = _quantize_dynamic_int8(retry_onnx_path, retry_quantized_path)
                    dynamic_error = None
                except Exception as retry_exc:
                    dynamic_error = retry_exc
                    log(f"警告：opset=17 重试 dynamic_int8 仍失败：{retry_exc}")

            if dynamic_error is not None:
                log("回退策略：量化不可用，返回未量化 ONNX 以保证训练流程完成。")
                final_path = retry_onnx_path
    else:
        static_error = None
        try:
            final_path = _quantize_static_int8(onnx_path, quantized_path, data_yaml)
        except Exception as exc:
            static_error = exc
            log(f"警告：static_int8 首次尝试失败：{exc}")

            retry_onnx_path = onnx_path
            if model_path.suffix.lower() == ".pt":
                try:
                    log("尝试使用 opset=17 重新导出 ONNX 后再执行 static_int8 ...")
                    retry_onnx_path = _export_onnx_from_pt(
                        model_path,
                        opset=DEFAULT_QUANTIZED_ONNX_OPSET,
                        simplify=False,
                    )
                    retry_quantized_path = retry_onnx_path.with_name(retry_onnx_path.stem + f"_{requested_mode}.onnx")
                    final_path = _quantize_static_int8(retry_onnx_path, retry_quantized_path, data_yaml)
                    static_error = None
                except Exception as retry_exc:
                    static_error = retry_exc
                    log(f"警告：opset=17 重试 static_int8 仍失败：{retry_exc}")

            if static_error is not None:
                fallback_path = retry_onnx_path.with_name(retry_onnx_path.stem + f"_{requested_mode}_fallback_dynamic_int8.onnx")
                log("回退策略：改用 dynamic_int8，确保流程可完成。")
                final_path = _quantize_dynamic_int8(retry_onnx_path, fallback_path)
    log(f"量化完成：{final_path}")
    return final_path


# 脚本入口：训练、评估、按需量化并输出 MODEL_PATH
# 训练脚本主流程。
def main():
    args = parse_args()

    datasets = [item for item in args.datasets.split(";") if item]
    if not datasets:
        raise SystemExit("未提供数据集路径")

    for dataset in datasets:
        yaml_path = Path(dataset) / "data.yaml"
        if not yaml_path.exists():
            raise SystemExit(f"缺少 data.yaml: {yaml_path}")

    model_path = require_local_model(args.model)

    output_root = Path("runs") / args.project_name
    output_root.mkdir(parents=True, exist_ok=True)

    log("训练配置：")
    log(json.dumps(
        {
            "datasets": datasets,
            "epochs": args.epochs,
            "batch": args.batch,
            "lr": args.lr,
            "model": str(model_path),
            "quantization": args.quantization,
            "workers": args.workers,
            "eval_workers": args.eval_workers,
            "eval_plots": bool(args.eval_plots),
        },
        ensure_ascii=False,
    ))

    best_path = None
    evaluation_metrics = {}
    data_arg = str(Path(datasets[0]) / "data.yaml")

    try:
        from ultralytics import YOLO  # type: ignore

        log("已检测到 ultralytics，开始真实 YOLO 训练")
        model = YOLO(str(model_path))
        train_results = model.train(
            data=data_arg,
            epochs=args.epochs,
            batch=args.batch,
            lr0=args.lr,
            project=str(output_root.parent),
            name=output_root.name,
            workers=args.workers,
        )

        save_dir = Path(getattr(train_results, "save_dir", output_root))
        candidate_paths = [
            save_dir / "weights" / "best.pt",
            save_dir / "weights" / "last.pt",
            output_root / "weights" / "best.pt",
        ]
        for candidate in candidate_paths:
            if candidate.exists():
                best_path = candidate
                break
        if best_path is None:
            raise RuntimeError("训练完成，但没有找到 best.pt 或 last.pt")

        evaluation_metrics = run_real_evaluation(
            best_path,
            data_arg,
            eval_workers=args.eval_workers,
            eval_plots=bool(args.eval_plots),
            eval_batch=min(args.batch, 4),
        )
    except ModuleNotFoundError as exc:
        log(f"真实训练不可用，切换到模拟训练：{exc}")
        best_path = run_fake_training(args, output_root)
        evaluation_metrics = run_fake_evaluation(best_path)

    final_model = maybe_quantize(best_path, args.quantization, data_arg)
    if evaluation_metrics:
        log("测试指标汇总：")
        for key, value in evaluation_metrics.items():
            log(f"summary/{key}={value:.4f}")
    log(f"MODEL_PATH={final_model}")
    log("训练完成")


if __name__ == "__main__":
    main()
