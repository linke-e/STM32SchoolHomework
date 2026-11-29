#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""bootstrap_emqx.py — EMQX 首次部署/凭据轮换引导脚本（Agent 06 / T-06 O2）

纯 Python 标准库（目标机器无 pip 依赖，见 deploy/emqx/README.md）。

职责（幂等，可重复执行）：
  1. 等待 Dashboard 管理 API 就绪（18083）。
  2. 登录 Dashboard；若初始密码为默认值则轮换为 .env 中的 EMQX_DASHBOARD_PASS。
  3. 确保 password_based:built_in_database 认证器存在（不存在则创建）。
  4. 创建/更新 MQTT 业务用户（网关 + 桌面，均 is_superuser=false）。
  5. 校验授权设置：no_match=deny（缺省 allow 必须被覆盖）；
     校验文件型授权器（etc/acl.conf）处于启用状态——规则本身不入库数据库，
     以 conf/acl.conf + docker-compose.yml 为唯一事实来源。
  6. 输出逐项结果（状态词汇 PASS/FAIL/BLOCKED，符合 AGENTS.md）。

退出码：0=全部通过；3=Broker 不可达；4=引导失败（含认证器/用户/授权校验失败）；
        2=.env 配置错误。

用法：
  python bootstrap_emqx.py [--env-file PATH] [--out JSON_REPORT_PATH]
"""
import argparse
import json
import socket
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

API_BASE = "/api/v5"
DEFAULT_TIMEOUT = 10.0
WAIT_TOTAL_S = 120.0


def fail(msg, code):
    print("[FAIL] %s" % msg)
    sys.exit(code)


def load_env(path):
    env = {}
    p = Path(path)
    if not p.is_file():
        fail("env file not found: %s (copy from .env.example)" % p, 2)
    for line in p.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            continue
        k, v = line.split("=", 1)
        env[k.strip()] = v.strip()
    return env


def require(env, keys):
    missing = [k for k in keys if not env.get(k)]
    bad = [k for k in keys if env.get(k, "").startswith("CHANGE_ME")]
    if missing:
        fail("missing .env keys: %s" % ", ".join(missing), 2)
    if bad:
        fail("placeholders not replaced (still CHANGE_ME_*): %s" % ", ".join(bad), 2)


class Api:
    def __init__(self, host, port):
        # EMQX Dashboard 18083 默认纯 HTTP（6.3.3 实测）；如启用 TLS 需改 scheme。
        self.base = "http://%s:%d%s" % (host, port, API_BASE)
        self.token = None
        self.host, self.port = host, port

    @staticmethod
    def _decode(raw):
        if not raw:
            return {}
        try:
            return json.loads(raw)
        except ValueError:
            return {"text": raw[:200].decode("utf-8", "replace")}

    def req(self, method, path, body=None, auth=False, timeout=DEFAULT_TIMEOUT):
        url = self.base + path
        data = json.dumps(body).encode("utf-8") if body is not None else None
        r = urllib.request.Request(url, data=data, method=method)
        r.add_header("Content-Type", "application/json")
        if auth and self.token:
            r.add_header("Authorization", "Bearer " + self.token)
        try:
            with urllib.request.urlopen(r, timeout=timeout) as resp:
                return resp.status, self._decode(resp.read())
        except urllib.error.HTTPError as e:
            return e.code, self._decode(e.read())
        except (urllib.error.URLError, socket.timeout, ConnectionError, OSError) as e:
            return None, {"error": str(e)}

    def tcp_open(self):
        try:
            s = socket.create_connection((self.host, self.port), timeout=3)
            s.close()
            return True
        except OSError:
            return False


def wait_dashboard(api):
    deadline = time.time() + WAIT_TOTAL_S
    while time.time() < deadline:
        if not api.tcp_open():
            print("[....] dashboard port %d not open yet, retrying..." % api.port)
        else:
            st, body = api.req("GET", "/status")
            if st == 200:
                print("[....] dashboard up: %s" % json.dumps(body))
                return True
            if st is not None:  # 端口开但 /status 404 也算就绪（旧版兼容路径差异）
                return True
        time.sleep(3)
    return False


def extract_token(body):
    """EMQX 5.x 返回 token 字段；新版本可能改名为 access_token。"""
    for key in ("token", "access_token", "auth_token"):
        if body.get(key):
            return body[key]
    return None


def login_and_set_password(api, user, target_pass, default_pass):
    """登录；若只能用默认密码登录，则轮换为目标密码。返回实际生效的密码来源。"""
    st, body = api.req("POST", "/login", {"username": user, "password": target_pass})
    if st == 200 and extract_token(body):
        api.token = extract_token(body)
        print("[PASS] dashboard login with configured password (already rotated)")
        return "configured"
    if default_pass and default_pass != target_pass:
        st2, body2 = api.req("POST", "/login", {"username": user, "password": default_pass})
        if st2 == 200 and extract_token(body2):
            api.token = extract_token(body2)
            st3, body3 = api.req("PUT", "/users/%s" % user, {"password": target_pass}, auth=True)
            if st3 in (200, 204):
                # 用新密码重新登录验证
                st4, body4 = api.req("POST", "/login", {"username": user, "password": target_pass})
                if st4 == 200 and extract_token(body4):
                    api.token = extract_token(body4)
                    print("[PASS] dashboard initial password rotated and re-verified")
                    return "rotated"
                fail("password rotation applied but re-login failed: %s %s" % (st4, body4), 4)
            fail("dashboard password rotation failed: %s %s" % (st3, body3), 4)
    fail("dashboard login failed with both configured and default password: %s %s" % (st, body), 4)


def ensure_authenticator(api):
    st, body = api.req("GET", "/authentication", auth=True)
    if st != 200:
        fail("GET /authentication failed: %s %s" % (st, body), 4)
    items = body if isinstance(body, list) else body.get("data", [])
    found = [a for a in items if a.get("mechanism") == "password_based"
             and a.get("backend") == "built_in_database"]
    if found:
        print("[PASS] authenticator present: password_based/built_in_database")
        return
    # EMQX 6.3.3 实测：backend 名为 built_in_database；必须显式指定 hash 算法。
    st, body = api.req("POST", "/authentication",
                       {"mechanism": "password_based", "backend": "built_in_database",
                        "password_hash_algorithm": {"name": "bcrypt"}}, auth=True)
    if st in (200, 201):
        print("[PASS] authenticator created: password_based/built_in_database (bcrypt)")
        return
    fail("cannot create authenticator: %s %s" % (st, body), 4)


def ensure_user(api, user_id, password, label):
    USERS = "/authentication/password_based:built_in_database/users"
    st, body = api.req("POST", USERS,
                       {"user_id": user_id, "password": password, "is_superuser": False},
                       auth=True)
    if st in (200, 201):
        print("[PASS] user created: %s (%s)" % (user_id, label))
        return
    # 已存在 → 更新密码保证与 .env 一致（幂等轮换）
    st2, body2 = api.req("PUT", "%s/%s" % (USERS, user_id),
                         {"password": password, "is_superuser": False}, auth=True)
    if st2 in (200, 204):
        print("[PASS] user updated (already existed): %s (%s)" % (user_id, label))
        return
    fail("cannot create/update user %s: create=%s %s / update=%s %s"
         % (user_id, st, body, st2, body2), 4)


def check_user_not_superuser(api, user_id):
    USERS = "/authentication/password_based:built_in_database/users"
    st, body = api.req("GET", "%s/%s" % (USERS, user_id), auth=True)
    if st != 200:
        fail("cannot read back user %s: %s %s" % (user_id, st, body), 4)
    if body.get("is_superuser"):
        fail("user %s is superuser — must be false" % user_id, 4)
    print("[PASS] user %s is_superuser=false" % user_id)


def ensure_file_authorizer(api):
    """EMQX 6.3.3 实测：默认 authorization.sources=[]，且 file 授权器无 path 字段——
    规则以字符串内联（rules），持久化于 emqx_data 卷（data/configs/cluster.hocon）。
    规则正文本体 = 仓库 deploy/emqx/conf/acl.conf，由本脚本读取上传。
    修改 ACL 流程：改 conf/acl.conf → 重跑本脚本（无需重启容器）。
    禁止在 Dashboard 改规则（写 data/authz/acl.conf 遮蔽仓库权威版本）。"""
    acl_path = Path(__file__).resolve().parent.parent / "conf" / "acl.conf"
    if not acl_path.is_file():
        fail("ACL rule file not found: %s" % acl_path, 2)
    rules = acl_path.read_text(encoding="utf-8")
    st, body = api.req("PUT", "/authorization/sources/file",
                       {"type": "file", "enable": True, "rules": rules}, auth=True)
    if st not in (200, 201, 204):
        fail("cannot register file authorizer: %s %s" % (st, body), 4)
    st, body = api.req("GET", "/authorization/sources", auth=True)
    # 6.3.3 实测响应形态：{"sources": [...]}（5.x 为裸列表；兜底逐键解析）
    items = body if isinstance(body, list) else \
        body.get("sources", body.get("data", []))
    file_src = [s for s in items if s.get("type") == "file" and s.get("enable", True)]
    if not file_src:
        fail("file authorizer not visible after registration: %s" % json.dumps(items), 4)
    print("[PASS] file authorizer registered with conf/acl.conf rules (%d rules bytes)"
          % len(rules))


def check_authorization(api):
    # 兜底策略：无规则命中必须拒绝（EMQX 默认 allow，compose 已显式覆盖；此处复核）
    st, body = api.req("GET", "/authorization/settings", auth=True)
    if st != 200:
        fail("GET /authorization/settings failed: %s %s" % (st, body), 4)
    no_match = body.get("no_match", body.get("no_match_action"))
    deny_action = body.get("deny_action")
    if no_match != "deny":
        fail("authorization no_match=%r (expected deny). Fix compose env "
             "EMQX_AUTHORIZATION__NO_MATCH then restart container." % no_match, 4)
    print("[PASS] authorization no_match=deny (deny_action=%s)" % deny_action)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--env-file", default=str(Path(__file__).resolve().parent.parent / ".env"))
    ap.add_argument("--out", default=None, help="write UTF-8 JSON result report")
    args = ap.parse_args()

    env = load_env(args.env_file)
    require(env, ["EMQX_DASHBOARD_USER", "EMQX_DASHBOARD_PASS",
                  "GW_USERNAME", "GW_PASSWORD", "DESKTOP_USERNAME", "DESKTOP_PASSWORD"])
    api = Api(env.get("EMQX_HTTP_HOST", "127.0.0.1"), int(env.get("EMQX_HTTP_PORT", "18083")))

    results = {}
    if not wait_dashboard(api):
        fail("dashboard not reachable after %ss" % WAIT_TOTAL_S, 3)
    results["dashboard"] = "PASS"

    login_and_set_password(api, env["EMQX_DASHBOARD_USER"], env["EMQX_DASHBOARD_PASS"],
                           default_pass="public")
    ensure_authenticator(api)
    ensure_user(api, env["GW_USERNAME"], env["GW_PASSWORD"], "gateway (ESP8266)")
    ensure_user(api, env["DESKTOP_USERNAME"], env["DESKTOP_PASSWORD"], "desktop (Qt)")
    check_user_not_superuser(api, env["GW_USERNAME"])
    check_user_not_superuser(api, env["DESKTOP_USERNAME"])
    check_authorization(api)
    ensure_file_authorizer(api)

    print("[PASS] bootstrap complete — next: python scripts/mqtt_smoke_test.py")
    if args.out:
        Path(args.out).write_text(json.dumps(
            {"script": "bootstrap_emqx.py", "results": results}, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
