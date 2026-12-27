"""Read latency under concurrent writes, using the actual XER media schema."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import sqlite3
import statistics
import tempfile
import threading
import time

schema = (Path(__file__).resolve().parents[1]/"video_editor/media_catalog.cc").read_text(encoding="utf8")
table = re.search(r'R"sql\((CREATE TABLE IF NOT EXISTS media .*?)\)sql"', schema, re.S)[1]


def bench(path, mode):
    db = sqlite3.connect(path)
    assert db.execute("PRAGMA journal_mode="+mode).fetchone()[0].upper() == mode
    db.execute(table)
    db.execute("CREATE UNIQUE INDEX media_path_uq ON media(path)")
    db.executemany("INSERT INTO media(path) VALUES (?)", ((str(i),) for i in range(5000)))
    db.commit()
    gate = threading.Barrier(2)
    def writer():
        connection = sqlite3.connect(path)
        try:
            gate.wait()
            for i in range(120):
                connection.execute("UPDATE media SET mtime=mtime+1 WHERE id=?", (1+i*37,))
                connection.commit()
                time.sleep(.001)
        finally:
            connection.close()
    durations = []
    peak = 0
    with ThreadPoolExecutor(1) as pool:
        task = pool.submit(writer)
        gate.wait()
        for i in range(600):
            start = time.perf_counter_ns()
            assert db.execute("SELECT * FROM media WHERE path=?", (str(i),)).fetchone()
            durations.append((time.perf_counter_ns()-start)/1000)
            for ext in ["-wal","-journal"]:
                try:
                    peak = max(peak, Path(str(path)+ext).stat().st_size)
                except FileNotFoundError:
                    pass
            time.sleep(.0005)
        task.result()
    db.close()
    return dict(mode=mode,p95_us=statistics.quantiles(durations,n=100)[94],peak_journal_bytes=peak)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        for i in range(3):
            for mode in ("DELETE","WAL"):
                print(json.dumps(bench(Path(folder)/(mode+str(i)),mode)),flush=True)
