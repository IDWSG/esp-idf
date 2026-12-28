#!/usr/bin/env python3
"""ESP32 MCP over MQTT 串口聊天 ServerApp.

链路:
  PC 串口工具 -> UART1 -> ESP32 -> MQTT(mcp_over_mqtt/uart/up)
  -> 本程序 -> LLM (OpenAI 兼容接口, 支持 MCP tool_calls)
  -> MQTT(mcp_over_mqtt/uart/down) -> ESP32 -> UART1 -> PC 串口工具

环境变量:
  MQTT_BROKER_HOST   默认 127.0.0.1 (PC 上本地 EMQX)
  MQTT_BROKER_PORT   默认 1883
  MQTT_USERNAME / MQTT_PASSWORD  可选
  LLM_API_KEY        必填 (不要写入代码)
  LLM_BASE_URL       默认 https://api.openai.com/v1
  LLM_MODEL          默认 deepseek-chat
  UART_UP_TOPIC      默认 mcp_over_mqtt/uart/up
  UART_DOWN_TOPIC    默认 mcp_over_mqtt/uart/down
"""

import json
import os
import queue
import threading
import time
import urllib.error
import urllib.request
import uuid
from typing import Any, Dict, List, Optional

import paho.mqtt.client as mqtt

BROKER_HOST = os.getenv("MQTT_BROKER_HOST", "127.0.0.1")
BROKER_PORT = int(os.getenv("MQTT_BROKER_PORT", "1883"))
MQTT_USER = os.getenv("MQTT_USERNAME") or None
MQTT_PASS = os.getenv("MQTT_PASSWORD") or None
LLM_API_KEY = os.getenv("LLM_API_KEY", "")
LLM_BASE_URL = os.getenv("LLM_BASE_URL", "https://api.openai.com/v1").rstrip("/")
LLM_MODEL = os.getenv("LLM_MODEL", "deepseek-chat")
TOPIC_UART_UP = os.getenv("UART_UP_TOPIC", "mcp_over_mqtt/uart/up")
TOPIC_UART_DOWN = os.getenv("UART_DOWN_TOPIC", "mcp_over_mqtt/uart/down")
CLIENT_SESSION_ID = uuid.uuid4().hex
CLIENT_ID = f"mcp_server_app_{CLIENT_SESSION_ID[:8]}"

PRESENCE_PREFIX = "$mcp-server/presence/"

SYSTEM_PROMPT = (
    "你是一个运行在 ESP32 设备上的串口聊天助手。用简洁的中文回复用户。"
    "设备通过 MCP 暴露了若干工具，需要读取或控制设备时请调用对应工具。"
)


class MCPOverMQTTClient:
    """与 vendored emqx/esp-mcp-over-mqtt SDK 对齐的最小 MCP over MQTT 客户端."""

    def __init__(self, mqtt_client: mqtt.Client):
        self.mqtt_client = mqtt_client
        self.server_name: Optional[str] = None
        self.server_id: Optional[str] = None
        self.rpc_topic: Optional[str] = None
        self.tools: List[Dict[str, Any]] = []
        self._req_id = 0
        self._pending: Dict[int, threading.Event] = {}
        self._responses: Dict[int, Dict[str, Any]] = {}
        self._lock = threading.Lock()
        self._ready = threading.Event()

    def _next_id(self) -> int:
        with self._lock:
            self._req_id += 1
            return self._req_id

    def _wait_response(self, req_id: int, timeout: float = 10.0) -> Optional[Dict[str, Any]]:
        ev = threading.Event()
        with self._lock:
            self._pending[req_id] = ev
        if not ev.wait(timeout):
            with self._lock:
                self._pending.pop(req_id, None)
            return None
        with self._lock:
            return self._responses.pop(req_id, None)

    def on_mqtt_message(self, client: mqtt.Client, userdata: Any, msg: mqtt.MQTTMessage) -> None:
        topic = msg.topic
        payload = msg.payload.decode("utf-8", errors="replace")

        if topic == TOPIC_UART_UP:
            userdata.put(("uart", payload.strip()))
            return

        if topic.startswith(PRESENCE_PREFIX):
            self._on_presence(topic, payload)
            return

        if self.rpc_topic and topic == self.rpc_topic:
            self._on_rpc(payload)

    def _on_presence(self, topic: str, payload: str) -> None:
        # $mcp-server/presence/{server_id}/{server_name}
        parts = topic[len(PRESENCE_PREFIX):].split("/", 1)
        if len(parts) != 2:
            return
        server_id, server_name = parts
        try:
            msg = json.loads(payload)
        except json.JSONDecodeError:
            return
        if msg.get("method") != "notifications/server/online":
            return
        if self._ready.is_set():
            return

        self.server_id = server_id
        self.server_name = server_name
        self.rpc_topic = f"$mcp-rpc/{CLIENT_SESSION_ID}/{server_id}/{server_name}"
        control_topic = f"$mcp-server/{server_id}/{server_name}"
        print(f"[MCP] discovered server: {server_name} (id={server_id})", flush=True)

        self.mqtt_client.subscribe(self.rpc_topic, qos=0)

        # initialize 必须携带 MQTT5 User Property: MCP-MQTT-CLIENT-ID
        props = mqtt.Properties(mqtt.PacketTypes.PUBLISH)
        props.UserProperty = [("MCP-MQTT-CLIENT-ID", CLIENT_SESSION_ID)]
        init_id = self._next_id()
        init_req = {
            "jsonrpc": "2.0",
            "id": init_id,
            "method": "initialize",
            "params": {
                "protocolVersion": "2024-11-05",
                "capabilities": {},
                "clientInfo": {"name": "mcp_uart_chat", "version": "1.0.0"},
            },
        }
        self.mqtt_client.publish(control_topic, json.dumps(init_req), qos=0, properties=props)
        resp = self._wait_response(init_id, timeout=5.0)
        if resp is None or "result" not in resp:
            print(f"[MCP] initialize failed: {resp}", flush=True)
            return

        self.mqtt_client.publish(
            self.rpc_topic,
            json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}),
            qos=0,
        )
        list_id = self._next_id()
        self.mqtt_client.publish(
            self.rpc_topic,
            json.dumps({"jsonrpc": "2.0", "id": list_id, "method": "tools/list"}),
            qos=0,
        )
        list_resp = self._wait_response(list_id, timeout=5.0)
        if list_resp and "result" in list_resp:
            self.tools = list_resp["result"].get("tools", [])
            print(f"[MCP] loaded {len(self.tools)} tools: "
                  f"{[t['name'] for t in self.tools]}", flush=True)
        self._ready.set()

    def _on_rpc(self, payload: str) -> None:
        try:
            msg = json.loads(payload)
        except json.JSONDecodeError:
            return
        req_id = msg.get("id")
        if req_id is None:
            return
        # initialize 请求的响应可能先于 rpc_topic 订阅完成，这里也兜底处理
        with self._lock:
            ev = self._pending.get(req_id)
            if ev is not None:
                self._responses[req_id] = msg
                ev.set()

    def call_tool(self, name: str, arguments: Dict[str, Any]) -> str:
        if not self.rpc_topic:
            return "MCP server not connected"
        req_id = self._next_id()
        req = {
            "jsonrpc": "2.0",
            "id": req_id,
            "method": "tools/call",
            "params": {"name": name, "arguments": arguments},
        }
        self.mqtt_client.publish(self.rpc_topic, json.dumps(req), qos=0)
        resp = self._wait_response(req_id, timeout=10.0)
        if resp is None:
            return f"tool {name} timeout"
        if "error" in resp:
            return f"tool {name} error: {resp['error']}"
        content = resp.get("result", {}).get("content", [])
        return "\n".join(item.get("text", "") for item in content if item.get("type") == "text")

    def openai_tools(self) -> List[Dict[str, Any]]:
        return [
            {
                "type": "function",
                "function": {
                    "name": t["name"],
                    "description": t.get("description", ""),
                    "parameters": t.get("inputSchema", {"type": "object", "properties": {}}),
                },
            }
            for t in self.tools
        ]


def llm_chat(messages: List[Dict[str, Any]], tools: List[Dict[str, Any]]) -> Dict[str, Any]:
    body: Dict[str, Any] = {"model": LLM_MODEL, "messages": messages}
    if tools:
        body["tools"] = tools
        body["tool_choice"] = "auto"
    req = urllib.request.Request(
        f"{LLM_BASE_URL}/chat/completions",
        data=json.dumps(body, ensure_ascii=False).encode("utf-8"),
        headers={
            "Content-Type": "application/json",
            "Authorization": f"Bearer {LLM_API_KEY}",
        },
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        raise RuntimeError(f"LLM HTTP {e.code}: {e.read().decode('utf-8', errors='replace')}") from e


def handle_chat(user_text: str, mcp: MCPOverMQTTClient) -> str:
    messages: List[Dict[str, Any]] = [
        {"role": "system", "content": SYSTEM_PROMPT},
        {"role": "user", "content": user_text},
    ]
    tools = mcp.openai_tools()

    for _ in range(5):
        data = llm_chat(messages, tools)
        choice = data.get("choices", [{}])[0].get("message", {})
        tool_calls = choice.get("tool_calls") or []
        if not tool_calls:
            return choice.get("content") or "(empty reply)"

        messages.append({
            "role": "assistant",
            "content": choice.get("content"),
            "tool_calls": tool_calls,
        })
        for call in tool_calls:
            fn = call.get("function", {})
            name = fn.get("name", "")
            try:
                arguments = json.loads(fn.get("arguments") or "{}")
            except json.JSONDecodeError:
                arguments = {}
            # SDK 要求参数名与数量严格匹配 inputSchema，按声明顺序重排
            schema = next((t for t in mcp.tools if t["name"] == name), None)
            if schema:
                props = schema.get("inputSchema", {}).get("properties", {})
                arguments = {k: arguments[k] for k in props if k in arguments}
            print(f"[TOOL] {name}({arguments})", flush=True)
            result = mcp.call_tool(name, arguments)
            print(f"[TOOL] -> {result}", flush=True)
            messages.append({
                "role": "tool",
                "tool_call_id": call.get("id"),
                "content": result,
            })
    return "工具调用轮次超限，请重试"


def publish_reply(client: mqtt.Client, text: str) -> None:
    # 分片发送，避免单次 MQTT 报文过大
    data = text.encode("utf-8")
    for i in range(0, len(data), 512):
        client.publish(TOPIC_UART_DOWN, data[i:i + 512], qos=1)


def main() -> None:
    if not LLM_API_KEY:
        print("error: 请先设置环境变量 LLM_API_KEY (勿写入代码)", flush=True)
        return

    inbox: "queue.Queue[tuple[str, str]]" = queue.Queue()
    mqtt_client = mqtt.Client(
        callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
        client_id=CLIENT_ID,
        protocol=mqtt.MQTTv5,
    )
    mcp = MCPOverMQTTClient(mqtt_client)
    mqtt_client.user_data_set(inbox)
    def on_connect(c: mqtt.Client, u: Any, flags: Any, rc: Any, props: Any) -> None:
        print(f"[MQTT] connected rc={rc}", flush=True)
        c.subscribe(TOPIC_UART_UP, qos=1)
        c.subscribe(PRESENCE_PREFIX + "#", qos=0)

    mqtt_client.on_connect = on_connect
    mqtt_client.on_message = mcp.on_mqtt_message

    if MQTT_USER:
        mqtt_client.username_pw_set(MQTT_USER, MQTT_PASS)

    print(f"[MQTT] connecting to {BROKER_HOST}:{BROKER_PORT}", flush=True)
    mqtt_client.connect(BROKER_HOST, BROKER_PORT, keepalive=30)
    mqtt_client.loop_start()

    # 同时支持 PC 控制台输入，方便没有外接串口设备时调试
    def console_reader() -> None:
        while True:
            try:
                line = input("pc> ").strip()
            except EOFError:
                break
            if line:
                inbox.put(("console", line))

    threading.Thread(target=console_reader, daemon=True).start()

    print("等待 ESP32 上线...（串口输入或 pc> 输入均可聊天，Ctrl+C 退出）", flush=True)
    while True:
        try:
            source, text = inbox.get(timeout=1.0)
        except queue.Empty:
            continue
        if text.lower() in ("exit", "quit"):
            break
        if not mcp._ready.is_set():
            print("[MCP] 设备尚未就绪，消息已忽略", flush=True)
            continue
        print(f"[{source}] {text}", flush=True)
        try:
            reply = handle_chat(text, mcp)
        except Exception as e:
            reply = f"服务异常: {e}"
            print(f"[ERROR] {e}", flush=True)
        print(f"[REPLY] {reply}", flush=True)
        publish_reply(mqtt_client, reply)

    mqtt_client.loop_stop()
    mqtt_client.disconnect()


if __name__ == "__main__":
    main()
