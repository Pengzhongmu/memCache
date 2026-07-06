#!/usr/bin/env python3
"""Test MetaService HTTP and HTTPS (mTLS) endpoints."""
import os, sys, signal, subprocess, time, tempfile, shutil, json, socket, glob

MMC_META_BIN = os.path.join(os.path.dirname(__file__), "output", "memcache", "bin", "mmc_meta_service")
LIBS = os.path.join(os.path.dirname(__file__), "output", "memcache", "lib64")
MEMFABRIC_LIBS = "/usr/local/memfabric_hybrid/latest/x86_64-linux/lib64"
LOG_DIR = "/var/log/memcache_hybrid/logs"

def ensure_deps():
    for p in [MMC_META_BIN, LIBS, MEMFABRIC_LIBS]:
        assert os.path.exists(p), f"not found: {p}"

def gen_certs(tmp):
    for f in ["ca.key", "ca.crt", "server.key", "server.csr", "server.crt",
              "client.key", "client.csr", "client.crt"]:
        p = os.path.join(tmp, f)
        if os.path.exists(p):
            return
    subprocess.run(["openssl", "req", "-x509", "-new", "-newkey", "rsa:3072", "-nodes",
                    "-keyout", os.path.join(tmp, "ca.key"), "-out", os.path.join(tmp, "ca.crt"),
                    "-days", "7", "-subj", "/CN=TestCA"], check=True, capture_output=True)
    subprocess.run(["openssl", "req", "-new", "-newkey", "rsa:3072", "-nodes",
                    "-keyout", os.path.join(tmp, "server.key"), "-out", os.path.join(tmp, "server.csr"),
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1"],
                   check=True, capture_output=True)
    subprocess.run(["openssl", "x509", "-req", "-in", os.path.join(tmp, "server.csr"),
                    "-CA", os.path.join(tmp, "ca.crt"), "-CAkey", os.path.join(tmp, "ca.key"),
                    "-CAcreateserial", "-out", os.path.join(tmp, "server.crt"), "-days", "7",
                    "-extfile", "-"],
                   input="subjectAltName=DNS:localhost,IP:127.0.0.1\n", text=True,
                   check=True, capture_output=True)
    subprocess.run(["openssl", "req", "-new", "-newkey", "rsa:3072", "-nodes",
                    "-keyout", os.path.join(tmp, "client.key"), "-out", os.path.join(tmp, "client.csr"),
                    "-subj", "/CN=TestClient"], check=True, capture_output=True)
    subprocess.run(["openssl", "x509", "-req", "-in", os.path.join(tmp, "client.csr"),
                    "-CA", os.path.join(tmp, "ca.crt"), "-CAkey", os.path.join(tmp, "ca.key"),
                    "-CAcreateserial", "-out", os.path.join(tmp, "client.crt"), "-days", "7"],
                   check=True, capture_output=True)

def find_free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]

def clear_logs():
    for p in glob.glob(f"{LOG_DIR}/mmc-meta*") + glob.glob(f"{LOG_DIR}/mmc-meta-audit*"):
        try:
            open(p, "w").close()
        except Exception:
            pass

def write_config(path, meta_port, cs_port, metrics_port, tls_config=None):
    scheme = "https" if tls_config else "http"
    with open(path, "w") as f:
        f.write(f"ock.mmc.meta_service_url = tcp://127.0.0.1:{meta_port}\n")
        f.write(f"ock.mmc.meta_service.config_store_url = tcp://127.0.0.1:{cs_port}\n")
        f.write(f"ock.mmc.meta_service.metrics_url = {scheme}://127.0.0.1:{metrics_port}\n")
        f.write("ock.mmc.log_level = info\n")
        f.write("ock.mmc.meta_service.metrics_report_interval_seconds = 0\n")
        if tls_config:
            f.write("ock.mmc.metrics.tls.enable = true\n")
            f.write(f"ock.mmc.metrics.tls.ca.path = {tls_config['ca_crt']}\n")
            f.write(f"ock.mmc.metrics.tls.cert.path = {tls_config['server_crt']}\n")
            f.write(f"ock.mmc.metrics.tls.key.path = {tls_config['server_key']}\n")
            f.write(f"ock.mmc.metrics.tls.package.path = {tls_config['package_path']}\n")

def start_meta(config_path, metrics_port, tls_config=None):
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = f"{LIBS}:{MEMFABRIC_LIBS}:{env.get('LD_LIBRARY_PATH', '')}"
    env["MMC_META_CONFIG_PATH"] = config_path
    clear_logs()
    proc = subprocess.Popen([MMC_META_BIN], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1)
    # check log for HTTP server status
    for _ in range(30):
        time.sleep(1)
        try:
            with open(f"{LOG_DIR}/mmc-meta.log") as f:
                content = f.read()
                if "HTTP server started on" in content:
                    return proc, True
                if "Failed to start HTTP server" in content:
                    break
        except Exception:
            pass
        if proc.poll() is not None:
            break
    return proc, False

def stop_meta(proc):
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()

def test_http(port):
    print(f"  Testing HTTP on port {port}...")
    r = subprocess.run(["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                        f"http://127.0.0.1:{port}/health"], capture_output=True, text=True, timeout=10)
    assert r.stdout.strip() == "200", f"health check failed: {r.stdout}"
    r2 = subprocess.run(["curl", "-s", f"http://127.0.0.1:{port}/health"], capture_output=True, text=True, timeout=10)
    data = json.loads(r2.stdout)
    assert data.get("status") == "ok", f"unexpected: {r2.stdout}"
    print("    /health -> 200 OK")
    r3 = subprocess.run(["curl", "-s", f"http://127.0.0.1:{port}/role"], capture_output=True, text=True, timeout=10)
    assert r3.stdout.strip() != "", f"/role empty: {r3.stdout}"
    print("    /role -> OK")
    print("  PASSED")

def test_https(port, ca_crt, client_crt, client_key):
    print(f"  Testing HTTPS (mTLS) on port {port}...")
    r = subprocess.run(["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                        "--cacert", ca_crt, "--cert", client_crt, "--key", client_key,
                        f"https://127.0.0.1:{port}/health"], capture_output=True, text=True, timeout=10)
    assert r.stdout.strip() == "200", f"HTTPS health check failed: {r.stdout}"
    print("    mTLS /health -> 200 OK")
    r2 = subprocess.run(["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                         "--cacert", ca_crt, f"https://127.0.0.1:{port}/health"],
                        capture_output=True, text=True, timeout=10)
    assert r2.stdout.strip() != "200", "mTLS should reject without client cert"
    print("    no client cert -> rejected (not 200)")
    print("  PASSED")

def cleanup_lock():
    p = "/tmp/mmc_meta_service.lock"
    os.path.exists(p) and os.remove(p)

def dump_log():
    try:
        with open(f"{LOG_DIR}/mmc-meta.log") as f:
            lines = f.readlines()
            for l in lines[-10:]:
                print(f"  [log] {l.rstrip()}")
    except Exception:
        pass

def main():
    ensure_deps()
    tmp = tempfile.mkdtemp(prefix="mmc_test_")
    try:
        gen_certs(tmp)
        cleanup_lock()

        # --- Test 1: Plain HTTP ---
        print("\n=== Test 1: Plain HTTP ===")
        cfg1 = os.path.join(tmp, "http.conf")
        http_port = find_free_port()
        meta_port = find_free_port()
        cs_port = find_free_port()
        write_config(cfg1, meta_port, cs_port, http_port)
        proc1, ok1 = start_meta(cfg1, http_port)
        if not ok1:
            print("  MetaService failed to start (HTTP mode). Last log lines:")
            dump_log()
            stop_meta(proc1)
            raise RuntimeError("FAILED")
        try:
            test_http(http_port)
        finally:
            stop_meta(proc1)
            cleanup_lock()

        # --- Test 2: HTTPS with mTLS ---
        print("\n=== Test 2: HTTPS with mTLS ===")
        cfg2 = os.path.join(tmp, "https.conf")
        https_port = find_free_port()
        meta_port2 = find_free_port()
        cs_port2 = find_free_port()
        tls_cfg = {
            "ca_crt": os.path.join(tmp, "ca.crt"),
            "server_crt": os.path.join(tmp, "server.crt"),
            "server_key": os.path.join(tmp, "server.key"),
            "package_path": "/usr/lib/x86_64-linux-gnu",
        }
        write_config(cfg2, meta_port2, cs_port2, https_port, tls_cfg)
        proc2, ok2 = start_meta(cfg2, https_port, tls_cfg)
        if not ok2:
            print("  MetaService failed to start (HTTPS mode). Last log lines:")
            dump_log()
            stop_meta(proc2)
            raise RuntimeError("FAILED")
        try:
            test_https(https_port, os.path.join(tmp, "ca.crt"),
                       os.path.join(tmp, "client.crt"), os.path.join(tmp, "client.key"))
        finally:
            stop_meta(proc2)
            cleanup_lock()

        print("\n=== ALL TESTS PASSED ===")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == "__main__":
    main()
