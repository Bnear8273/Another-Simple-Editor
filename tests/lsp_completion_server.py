"""Local stdio fixture for completion/analysis ordering; never opens sockets."""
import json
import sys

scenario = sys.argv[1]
uri = ""
version = 1
requests = 0


def send(message):
    body = json.dumps({"jsonrpc": "2.0", **message}).encode()
    sys.stdout.buffer.write(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
    sys.stdout.buffer.flush()


def analyzed():
    send({"method": "textDocument/publishDiagnostics", "params": {
        "uri": uri, "version": version, "diagnostics": []}})


while True:
    header = sys.stdin.buffer.readline()
    if not header:
        break
    length = int(header.split(b":", 1)[1])
    while sys.stdin.buffer.readline().strip():
        pass
    message = json.loads(sys.stdin.buffer.read(length))
    method = message.get("method")
    if method == "initialize":
        if scenario in ("trigger-context", "incomplete-context"):
            assert message["params"]["capabilities"]["textDocument"]["completion"]["contextSupport"] is True
        send({"id": message["id"], "result": {"capabilities": {"completionProvider": {"triggerCharacters": [".", ":"]}}}})
    elif method == "textDocument/didOpen":
        document = message["params"]["textDocument"]
        uri, version = document["uri"], document["version"]
    elif method == "textDocument/didChange":
        version = message["params"]["textDocument"]["version"]
    elif method == "textDocument/completion":
        if scenario == "trigger-context":
            assert message["params"]["context"] == {"triggerKind": 2, "triggerCharacter": "."}
        elif scenario == "incomplete-context":
            assert message["params"]["context"] == {"triggerKind": 3}
        requests += 1
        if requests == 1 and scenario == "analysis-first":
            analyzed()
        items = [] if requests == 1 or scenario == "still-empty" else [{"label": "cout"}]
        send({"id": message["id"], "result": {"isIncomplete": False, "items": items}})
        if requests == 1 and scenario != "analysis-first":
            analyzed()
