#!/usr/bin/env python3
"""
generate_logs.py — Synthetic log file generator for LogSearcher benchmarks.

Generates realistic-looking log files with configurable:
  - Total file size (1GB, 5GB, etc.)
  - Log level distribution (DEBUG, INFO, WARN, ERROR, FATAL)
  - Timestamp format
  - Stack traces (for ERROR/FATAL entries)
  - Configurable patterns to inject (for search testing)

Usage:
  python generate_logs.py --size 1GB --output testdata/generated/
  python generate_logs.py --size 5GB --output testdata/generated/ --inject "ConnectionTimeout"
"""

import argparse
import os
import random
import string
import time
from datetime import datetime, timedelta

# ── Log templates ────────────────────────────────────────────────────────────
LOG_LEVELS = {
    "DEBUG": 0.30,   # 30% of lines
    "INFO":  0.40,   # 40% of lines
    "WARN":  0.15,   # 15% of lines
    "ERROR": 0.12,   # 12% of lines
    "FATAL": 0.03,   # 3% of lines
}

SERVICES = [
    "api-gateway", "auth-service", "user-service", "payment-service",
    "order-service", "notification-service", "search-service",
    "cache-layer", "db-proxy", "load-balancer",
]

DEBUG_MESSAGES = [
    "Processing request id={req_id}",
    "Cache hit for key={key}",
    "Query executed in {ms}ms",
    "Connection pool stats: active={active}, idle={idle}",
    "Received heartbeat from node-{node}",
]

INFO_MESSAGES = [
    "Request completed: method=GET path=/api/v1/users status=200 latency={ms}ms",
    "Request completed: method=POST path=/api/v1/orders status=201 latency={ms}ms",
    "Scheduled job {job_name} started",
    "Database migration applied: version={version}",
    "User login successful: user_id={user_id}",
    "Cache eviction: freed {mb}MB from slab-{slab}",
]

WARN_MESSAGES = [
    "Slow query detected: {ms}ms for SELECT * FROM users WHERE id={user_id}",
    "Connection pool exhausted, waiting for available connection",
    "Rate limit approaching: {rate}/s (limit: {limit}/s)",
    "Retry attempt {attempt}/3 for external API call",
    "Memory usage above threshold: {pct}% used",
    "Disk space low on /var/log: {pct}% used",
]

ERROR_MESSAGES = [
    "ConnectionTimeout: Failed to connect to {host}:{port} after {ms}ms",
    "NullPointerException at com.service.Handler.process(Handler.java:{line})",
    "Database connection lost: PostgreSQL at {host}:5432",
    "Authentication failed for user_id={user_id}: invalid token",
    "Request failed: method=POST path=/api/v1/payment status=500 error=\"{error}\"",
    "OutOfMemoryError: Java heap space - requested {mb}MB",
]

FATAL_MESSAGES = [
    "PANIC: Unrecoverable state corruption detected in partition-{part}",
    "Segmentation fault in worker thread {tid}",
    "Kernel OOM killer invoked: process {pid} killed",
    "CRITICAL: Data integrity check failed for table={table}",
]

STACK_TRACE_TEMPLATE = """    at com.logsearcher.{service}.{cls}.{method}({cls}.java:{line})
    at com.logsearcher.core.RequestHandler.handle(RequestHandler.java:{line2})
    at com.logsearcher.core.Pipeline.execute(Pipeline.java:{line3})
    at com.logsearcher.server.WorkerThread.run(WorkerThread.java:{line4})
    at java.lang.Thread.run(Thread.java:750)"""

JAVA_CLASSES = [
    "ConnectionManager", "QueryExecutor", "CacheManager",
    "SessionHandler", "PaymentProcessor", "AuthValidator",
    "MessageBroker", "DataSerializer", "ConfigLoader",
]

JAVA_METHODS = [
    "process", "execute", "validate", "connect",
    "authenticate", "serialize", "dispatch", "handle",
]


def parse_size(size_str: str) -> int:
    """Parse a human-readable size string (e.g., '1GB', '500MB') into bytes."""
    size_str = size_str.upper().strip()
    multipliers = {"B": 1, "KB": 1024, "MB": 1024**2, "GB": 1024**3, "TB": 1024**4}
    for suffix, mult in sorted(multipliers.items(), key=lambda x: -len(x[0])):
        if size_str.endswith(suffix):
            return int(float(size_str[:-len(suffix)]) * mult)
    return int(size_str)


def random_id(length=8):
    return ''.join(random.choices(string.ascii_lowercase + string.digits, k=length))


def generate_line(level: str, timestamp: datetime, inject_pattern: str = None) -> str:
    """Generate a single log line."""
    service = random.choice(SERVICES)
    ts = timestamp.strftime("%Y-%m-%d %H:%M:%S.") + f"{random.randint(0, 999):03d}"

    # Occasionally inject the target pattern
    if inject_pattern and random.random() < 0.001:  # ~0.1% of lines
        msg = f"{inject_pattern}: triggered in request {random_id()}"
    else:
        templates = {
            "DEBUG": DEBUG_MESSAGES,
            "INFO": INFO_MESSAGES,
            "WARN": WARN_MESSAGES,
            "ERROR": ERROR_MESSAGES,
            "FATAL": FATAL_MESSAGES,
        }
        msg = random.choice(templates[level]).format(
            req_id=random_id(),
            key=f"user:{random.randint(1, 100000)}",
            ms=random.randint(1, 5000),
            active=random.randint(1, 50),
            idle=random.randint(0, 20),
            node=random.randint(1, 32),
            job_name=f"cleanup-{random_id(4)}",
            version=f"{random.randint(1,50)}.{random.randint(0,99)}",
            user_id=random.randint(10000, 99999),
            mb=random.randint(1, 8192),
            slab=random.randint(0, 15),
            rate=random.randint(100, 10000),
            limit=random.randint(5000, 50000),
            attempt=random.randint(1, 3),
            pct=random.randint(70, 99),
            host=f"10.0.{random.randint(0,255)}.{random.randint(1,254)}",
            port=random.choice([5432, 6379, 8080, 9200, 27017]),
            line=random.randint(50, 500),
            error=random.choice(["InternalServerError", "ServiceUnavailable", "GatewayTimeout"]),
            part=random.randint(0, 63),
            tid=random.randint(1, 64),
            pid=random.randint(1000, 65535),
            table=random.choice(["users", "orders", "sessions", "payments"]),
        )

    line = f"[{ts}] [{level:5s}] [{service:24s}] {msg}\n"

    # Add stack trace for ERROR/FATAL (50% chance)
    if level in ("ERROR", "FATAL") and random.random() < 0.5:
        cls = random.choice(JAVA_CLASSES)
        method = random.choice(JAVA_METHODS)
        trace = STACK_TRACE_TEMPLATE.format(
            service=service.replace("-", "."),
            cls=cls,
            method=method,
            line=random.randint(50, 500),
            line2=random.randint(50, 500),
            line3=random.randint(50, 500),
            line4=random.randint(50, 500),
        )
        line += trace + "\n"

    return line


def weighted_choice(weights: dict) -> str:
    """Pick a random key based on weights."""
    items = list(weights.keys())
    probs = list(weights.values())
    return random.choices(items, weights=probs, k=1)[0]


def generate_log_file(filepath: str, target_bytes: int, inject_pattern: str = None):
    """Generate a single log file of approximately target_bytes."""
    print(f"Generating {filepath} ({target_bytes / (1024**3):.2f} GB)...")

    bytes_written = 0
    base_time = datetime(2024, 1, 1, 0, 0, 0)
    line_count = 0

    # Write in chunks for better I/O performance
    buffer_size = 16 * 1024 * 1024  # 16 MB buffer
    buffer = []
    buffer_bytes = 0

    with open(filepath, 'w', encoding='utf-8') as f:
        start_time = time.time()

        while bytes_written < target_bytes:
            # Advance timestamp (1-500ms per line)
            base_time += timedelta(milliseconds=random.randint(1, 500))
            level = weighted_choice(LOG_LEVELS)

            line = generate_line(level, base_time, inject_pattern)
            buffer.append(line)
            buffer_bytes += len(line.encode('utf-8'))
            line_count += 1

            if buffer_bytes >= buffer_size:
                content = ''.join(buffer)
                f.write(content)
                bytes_written += len(content.encode('utf-8'))
                buffer.clear()
                buffer_bytes = 0

                # Progress
                pct = (bytes_written / target_bytes) * 100
                elapsed = time.time() - start_time
                rate = bytes_written / elapsed / (1024**2)  # MB/s
                print(f"  {pct:5.1f}% | {bytes_written / (1024**3):.2f} GB | "
                      f"{line_count:,} lines | {rate:.0f} MB/s", end='\r')

        # Flush remaining buffer
        if buffer:
            content = ''.join(buffer)
            f.write(content)
            bytes_written += len(content.encode('utf-8'))

    elapsed = time.time() - start_time
    print(f"\n  Done: {bytes_written / (1024**3):.2f} GB, "
          f"{line_count:,} lines in {elapsed:.1f}s "
          f"({bytes_written / elapsed / (1024**2):.0f} MB/s)")


def main():
    parser = argparse.ArgumentParser(
        description="Generate synthetic log files for LogSearcher benchmarks."
    )
    parser.add_argument("--size", default="1GB",
                        help="Target file size (e.g., 500MB, 1GB, 5GB)")
    parser.add_argument("--output", default="testdata/generated",
                        help="Output directory")
    parser.add_argument("--files", type=int, default=1,
                        help="Number of files to generate")
    parser.add_argument("--inject", default=None,
                        help="Pattern to inject into logs for search testing")
    parser.add_argument("--seed", type=int, default=42,
                        help="Random seed for reproducibility")

    args = parser.parse_args()

    random.seed(args.seed)
    target_bytes = parse_size(args.size)
    os.makedirs(args.output, exist_ok=True)

    for i in range(args.files):
        if args.files == 1:
            filename = "application.log"
        else:
            filename = f"application_{i:03d}.log"

        filepath = os.path.join(args.output, filename)
        per_file_bytes = target_bytes // args.files
        generate_log_file(filepath, per_file_bytes, args.inject)

    print(f"\nAll files generated in: {args.output}")


if __name__ == "__main__":
    main()
