#!/usr/bin/env python3
"""Deterministic local completion provider for GUI context tests."""
import json
import os
import sys

text = ""

while True:
    header = sys.stdin.buffer.readline()
    if not header:
        break
    length = int(header.split(b':', 1)[1])
    while sys.stdin.buffer.readline().strip():
        pass
    message = json.loads(sys.stdin.buffer.read(length))
    method = message.get('method')
    if method == 'initialize':
        result = {'capabilities': {'completionProvider': {'triggerCharacters': ['.', '/', '"']}}}
    elif method == 'textDocument/didOpen':
        text = message['params']['textDocument']['text']
        continue
    elif method == 'textDocument/didChange':
        text = message['params']['contentChanges'][0]['text']
        continue
    elif method == 'textDocument/completion':
        incomplete = os.environ.get('ASE_TEST_INCOMPLETE') == '1'
        if incomplete and 'retu' in text:
            assert message['params']['context']['triggerKind'] == 3
        if os.environ.get('ASE_TEST_VARIADIC') == '1':
            pos = message['params']['position']
            start = max(0, pos['character'] - 3)
            insertion = 'printf(${1:const char *__restrict  _Nonnull format, ...})'
            items = [{'label': 'printf(const char *format, ...)', 'filterText': 'printf', 'kind': 3,
                      'insertTextFormat': 2, 'insertText': insertion,
                      'textEdit': {'range': {'start': {'line': pos['line'], 'character': start},
                                             'end': pos}, 'newText': insertion}}]
        elif os.environ.get('ASE_TEST_RANKING') == '1':
            items = [{'label': 'readTheValue', 'sortText': '000'}, {'label': 'return', 'sortText': '999'}]
        else:
            items = [{'label': 'return', 'kind': 14}]
        result = {'isIncomplete': incomplete, 'items': items}
    else:
        continue
    body = json.dumps({'jsonrpc': '2.0', 'id': message['id'], 'result': result}).encode()
    sys.stdout.buffer.write(f'Content-Length: {len(body)}\r\n\r\n'.encode() + body)
    sys.stdout.buffer.flush()
