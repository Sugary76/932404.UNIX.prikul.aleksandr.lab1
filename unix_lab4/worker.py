import json
import os
import socket
import time
import pika

RABBITMQ_HOST = os.getenv("RABBITMQ_HOST", "rabbitmq")
TASKS_QUEUE = "palindrome_tasks"
RESULTS_QUEUE = "palindrome_results"
WORKER_ID = socket.gethostname()


def is_palindrome(n: int) -> bool:
    if n < 0:
        return False
    s = str(n)
    return s == s[::-1]


def count_palindromes_in_range(start: int, end: int) -> int:
    if start > end:
        raise ValueError(f"Invalid block range: {start} > {end}")
    return sum(1 for num in range(max(0, start), end + 1) if is_palindrome(num))


def connect_rabbitmq(host: str, attempts: int = 15, delay: float = 2.0) -> pika.BlockingConnection:
    params = pika.ConnectionParameters(host=host, heartbeat=60)
    for i in range(1, attempts + 1):
        try:
            return pika.BlockingConnection(params)
        except pika.exceptions.AMQPConnectionError:
            print(f"Worker {WORKER_ID}: waiting for RabbitMQ ({i}/{attempts})")
            time.sleep(delay)
    raise RuntimeError("Failed to connect to RabbitMQ")


def main() -> None:
    connection = connect_rabbitmq(RABBITMQ_HOST)
    channel = connection.channel()

    channel.queue_declare(queue=TASKS_QUEUE, durable=True)
    channel.queue_declare(queue=RESULTS_QUEUE, durable=True)
    channel.basic_qos(prefetch_count=1)

    def handle_task(ch, method, properties, body):
        data = json.loads(body.decode("utf-8"))
        block_id = data["block_id"]
        start = data["start"]
        end = data["end"]

        t0 = time.perf_counter()
        count = count_palindromes_in_range(start, end)
        elapsed_ms = (time.perf_counter() - t0) * 1000

        result = {
            "block_id": block_id,
            "worker_id": WORKER_ID,
            "count": count,
        }
        ch.basic_publish(
            exchange="",
            routing_key=RESULTS_QUEUE,
            body=json.dumps(result).encode("utf-8"),
            properties=pika.BasicProperties(delivery_mode=2),
        )
        ch.basic_ack(delivery_tag=method.delivery_tag)
        print(f"Worker {WORKER_ID}: block {block_id} [{start}..{end}] -> {count} ({elapsed_ms:.1f} ms)")

    channel.basic_consume(queue=TASKS_QUEUE, on_message_callback=handle_task)
    print(f"Worker {WORKER_ID}: started")
    try:
        channel.start_consuming()
    except KeyboardInterrupt:
        channel.stop_consuming()
    finally:
        if connection.is_open:
            connection.close()


if __name__ == "__main__":
    main()