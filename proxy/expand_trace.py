#!/usr/bin/env python3

import argparse
import json
import math
import re
from datetime import datetime, timedelta
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import pandas as pd


def parse_timestamp(ts_str: str) -> Optional[datetime]:
    try:
        return datetime.fromisoformat(ts_str)
    except (ValueError, TypeError):
        return None


def parse_reused_from(value) -> Optional[int]:
    if value is None or value == "N/A":
        return None
    try:
        return int(str(value).lstrip("#"))
    except (ValueError, AttributeError):
        return None


def parse_request_id(value) -> Optional[int]:
    if value is None:
        return None
    if isinstance(value, float) and math.isnan(value):
        return None
    text = str(value).strip()
    if not text:
        return None
    match = re.search(r"\d+", text)
    if not match:
        return None
    return int(match.group())


def to_int(value) -> int:
    if value is None:
        return 0
    if isinstance(value, float) and math.isnan(value):
        return 0
    return int(round(float(value)))


def load_from_jsonl(input_path: str) -> List[dict]:
    requests = []
    with open(input_path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                data = json.loads(line)
                requests.append({
                    "id": data["id"],
                    "elapsed_seconds": data["elapsed_seconds"],
                    "token_count": data["token_count"],
                    "reused_from": data["reused_from"],
                    "reuse_rate": data["reuse_rate"],
                    "reused_token_count": data["reused_token_count"],
                })
    return requests


def load_from_xlsx(input_path: str) -> List[dict]:
    df = pd.read_excel(input_path)
    if df.shape[1] < 6:
        raise ValueError("xlsx file must have at least 6 columns: 节点, 经过时间(s), Token数, 复用来源, 复用率(%), 复用Token数")

    col_node = df.columns[0]
    col_time = df.columns[1]
    col_tokens = df.columns[2]
    col_source = df.columns[3]
    col_reuse_rate = df.columns[4]
    col_reuse_tokens = df.columns[5]

    requests = []
    for _, row in df.iterrows():
        node_id = parse_request_id(row[col_node])
        if node_id is None:
            continue

        elapsed = float(row[col_time])
        token_count = to_int(row[col_tokens])
        source_id = parse_request_id(row[col_source])
        reuse_rate_val = row[col_reuse_rate]
        if isinstance(reuse_rate_val, str) and reuse_rate_val.endswith("%"):
            reuse_rate = reuse_rate_val
        else:
            reuse_rate = f"{float(reuse_rate_val) * 100:.2f}%"
        reused_token_count = to_int(row[col_reuse_tokens])

        reused_from = f"#{source_id}" if source_id is not None else "N/A"

        requests.append({
            "id": node_id,
            "elapsed_seconds": elapsed,
            "token_count": token_count,
            "reused_from": reused_from,
            "reuse_rate": reuse_rate,
            "reused_token_count": reused_token_count,
        })

    requests.sort(key=lambda x: (x["elapsed_seconds"], x["id"]))
    return requests


def expand_requests(input_path: str, output_path: str, n: int):
    path = Path(input_path)
    if path.suffix.lower() in (".xlsx", ".xls"):
        original_requests = load_from_xlsx(input_path)
    else:
        original_requests = load_from_jsonl(input_path)

    expanded: List[dict] = []
    current_id = 0
    current_elapsed = 0.0

    id_mapping: Dict[Tuple[int, int], int] = {}

    for req in original_requests:
        orig_id = req["id"]
        orig_source_id = parse_reused_from(req.get("reused_from"))

        for copy_idx in range(n):
            current_id += 1
            current_elapsed += 0.001
            elapsed = round(current_elapsed, 6)

            id_mapping[(orig_id, copy_idx)] = current_id

            expanded.append({
                "id": current_id,
                "elapsed_seconds": elapsed,
                "token_count": req["token_count"],
                "reuse_rate": req["reuse_rate"],
                "reused_token_count": req["reused_token_count"],
                "original_id": orig_id,
                "copy_idx": copy_idx,
                "original_source_id": orig_source_id,
            })

    for req in expanded:
        if req["original_source_id"] is not None:
            source_new_id = id_mapping.get(
                (req["original_source_id"], req["copy_idx"])
            )
            req["reused_from"] = (
                f"#{source_new_id}" if source_new_id is not None else "N/A"
            )
        else:
            req["reused_from"] = "N/A"

    output_path_obj = Path(output_path)
    if output_path_obj.suffix.lower() in (".xlsx", ".xls"):
        _save_xlsx(expanded, output_path)
    else:
        _save_jsonl(expanded, output_path)

    print(f"Original: {len(original_requests)} requests")
    print(f"Expanded: {len(original_requests)} x {n} = {len(expanded)} requests")
    print(f"Output: {output_path}")


def _save_jsonl(expanded: List[dict], output_path: str):
    with open(output_path, "w", encoding="utf-8") as f:
        for req in expanded:
            output = {
                "id": req["id"],
                "elapsed_seconds": req["elapsed_seconds"],
                "token_count": req["token_count"],
                "reused_from": req["reused_from"],
                "reuse_rate": req["reuse_rate"],
                "reused_token_count": req["reused_token_count"],
            }
            if "timestamp" in req:
                output["timestamp"] = req["timestamp"]
            f.write(json.dumps(output, ensure_ascii=False) + "\n")


def _save_xlsx(expanded: List[dict], output_path: str):
    rows = []
    for req in expanded:
        rows.append({
            "节点": f"#{req['id']}",
            "经过时间(s)": req["elapsed_seconds"],
            "Token数": req["token_count"],
            "复用来源": req["reused_from"],
            "复用率(%)": req["reuse_rate"],
            "复用Token数": req["reused_token_count"],
        })
    df = pd.DataFrame(rows)
    df["复用来源"] = df["复用来源"].astype(str)
    df.to_excel(output_path, index=False)


def main():
    parser = argparse.ArgumentParser(
        description="Expand request traces by copying n times with time offsets"
    )
    parser.add_argument("-i", "--input", type=str, required=True, help="Input file (JSONL or XLSX)")
    parser.add_argument("-o", "--output", type=str, required=True, help="Output file (JSONL or XLSX)")
    parser.add_argument("-n", "--multiply", type=int, required=True, help="Expansion factor")
    args = parser.parse_args()

    if args.multiply < 1:
        raise ValueError("n must be >= 1")

    expand_requests(args.input, args.output, args.multiply)


if __name__ == "__main__":
    main()
