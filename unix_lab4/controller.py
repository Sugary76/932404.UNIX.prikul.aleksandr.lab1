import json
import os
import time
from collections import Counter
import pika

RABBITMQ_HOST = os.getenv("RABBITMQ_HOST", "rabbitmq")
TASKS_QUEUE = "palindrome_tasks"
RESULTS_QUEUE = "palindrome_results"

RANGE_START = int(os.getenv("RANGE_START", "1"))
RANGE_END = int(os.getenv("RANGE_END", "10000000"))
NUM_BLOCKS = int(os.getenv("NUM_BLOCKS", "500"))


def build_blocks(start: int, end: int, num_blocks: int) -> list[tuple[int, int]]:
    if start > end:
        raise ValueError(f"RANGE_START ({start}) must be <= RANGE_END ({end})")
    if num_blocks <= 0:
        raise ValueError("NUM_BLOCKS must be > 0")

    total = end - start + 1
    actual_blocks = min(num_blocks, total)
    base, rem = divmod(total, actual_blocks)

    blocks = []
    cur = start
    for i in range(actual_blocks):
        size = base + (1 if i < rem else 0)
        nxt = cur + size - 1
        blocks.append((cur, nxt))
        cur = nxt + 1
    return blocks


def connect_rabbitmq(host: str, attempts: int = 15, delay: float = 2.0) -> pika.BlockingConnection:
    params = pika.ConnectionParameters(host=host, heartbeat=60)
    for i in range(1, attempts + 1):
        try:
            return pika.BlockingConnection(params)
        except pika.exceptions.AMQPConnectionError:
            print(f"Controller: waiting for RabbitMQ ({i}/{attempts})")
            time.sleep(delay)
    raise RuntimeError("Failed to connect to RabbitMQ")


def main() -> None:
    blocks = build_blocks(RANGE_START, RANGE_END, NUM_BLOCKS)
    total_blocks = len(blocks)

    connection = connect_rabbitmq(RABBITMQ_HOST)
    channel = connection.channel()

    try:
        channel.queue_declare(queue=TASKS_QUEUE, durable=True)
        channel.queue_declare(queue=RESULTS_QUEUE, durable=True)
        channel.queue_purge(queue=TASKS_QUEUE)
        channel.queue_purge(queue=RESULTS_QUEUE)

        t0 = time.perf_counter()
        for idx, (b_start, b_end) in enumerate(blocks, start=1):
            msg = {"block_id": idx, "start": b_start, "end": b_end}
            channel.basic_publish(
                exchange="",
                routing_key=TASKS_QUEUE,
                body=json.dumps(msg).encode("utf-8"),
                properties=pika.BasicProperties(delivery_mode=2),
            )

        received = 0
        total_palindromes = 0
        by_worker: Counter[str] = Counter()

        def handle_result(ch, method, properties, body):
            nonlocal received, total_palindromes
            res = json.loads(body.decode("utf-8"))
            received += 1
            total_palindromes += res["count"]
            by_worker[res["worker_id"]] += 1
            ch.basic_ack(delivery_tag=method.delivery_tag)

            if received >= total_blocks:
                ch.stop_consuming()

        channel.basic_consume(queue=RESULTS_QUEUE, on_message_callback=handle_result)
        channel.start_consuming()
        elapsed = time.perf_counter() - t0
    finally:
        if connection.is_open:
            connection.close()

    print(f"Range: [{RANGE_START}..{RANGE_END}], blocks: {received}/{total_blocks}")
    print(f"Total palindromes: {total_palindromes}")
    if RANGE_START == 1 and RANGE_END == 10_000_000:
        print(f"Expected for [1..10000000]: 10998 (exact_match={total_palindromes == 10998})")
    print(f"Elapsed time: {elapsed:.3f} s")
    print("Blocks per worker:")
    for worker_id, cnt in sorted(by_worker.items()):
        print(f"  {worker_id}: {cnt}")


if __name__ == "__main__":
    main()