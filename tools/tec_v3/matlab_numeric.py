"""Small closed MATLAB-like grammar for real-valued *data* examples only.

Programs use one assignment per line. No paths, implicit function calls, indexing,
objects, file I/O, shell access, generated code or execution of corpus scripts.
The static analyzer imports the expression parser, not the evaluation entry point.
"""
from __future__ import annotations

import argparse
import json
import math
import re

SCHEMA = "tec.matlab-numeric.v1"
NAME = re.compile(r"[A-Za-z][A-Za-z_0-9]{0,62}")
MAX_ELEMENTS = 2048
MAX_DEPTH = 40
MAX_STATEMENTS = 128
MAX_WORK = 1000000
MAX_EXPRESSION = 8192
MAX_TOKENS = 512
MAX_PROGRAM = 65536
NUMBER = re.compile(r"[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?", re.ASCII)


def literal(expr):
    """Accept finite scalar/matrix literals, never expressions or workspace code."""
    s = expr.strip()
    if not s or len(s) > 8192:
        return None
    sign = -1 if s.startswith("-[") else 1
    if s.startswith(("-[", "+[")):
        s = s[1:]
    if s.startswith("[") and s.endswith("]"):
        rows = [re.split(r"\s*,\s*|\s+", row.strip()) for row in s[1:-1].split(";")]
    else:
        rows = [[s]]
    if (not rows or not rows[0] or len(rows) * len(rows[0]) > 2048 or
            any(len(row) != len(rows[0]) for row in rows)):
        return None
    if not all(NUMBER.fullmatch(x) for row in rows for x in row):
        return None
    result = [[sign * float(x) for x in row] for row in rows]
    return result if all(math.isfinite(x) for row in result for x in row) else None



# Keep the first dot of .*, ./ and .' out of preceding numeric tokens.
TOKEN = re.compile(r"(?P<number>(?:\d+(?:\.(?![*/'])\d*)?|\.\d+)(?:[Ee][+-]?\d+)?)"
                   r"|(?P<name>[A-Za-z][A-Za-z_0-9]*)|(?P<matrix>\[[^][]*\])"
                   r"|(?P<op>\.[*/']|[-+*/\\:()'])|(?P<space>[ \t]+)", re.ASCII)
OPS = {"+": "add", "-": "sub", "*": "mul", "/": "div", "\\": "solve",
       ".*": "element_mul", "./": "element_div"}
UNARY = {"neg", "transpose"}
RESERVED = set("if else elseif end for parfor while switch case otherwise try catch "
               "return break continue global persistent function classdef properties "
               "methods arguments true false inf nan Inf NaN".split())


def _tokens(source):
    if len(source) > MAX_EXPRESSION:
        raise ValueError("expression_limit")
    i, tokens = 0, []
    while i < len(source):
        hit = TOKEN.match(source, i)
        if not hit:
            raise ValueError("unsupported_syntax")
        i = hit.end()
        if hit.lastgroup != "space":
            tokens.append((hit.lastgroup, hit[0]))
            if len(tokens) > MAX_TOKENS:
                raise ValueError("token_limit")
    tokens.append(("end", ""))
    return tokens


def _name(text):
    if type(text) is not str or NAME.fullmatch(text) is None or text in RESERVED:
        raise ValueError("invalid_numeric_identifier")
    return text


class _Parser:
    def __init__(self, source):
        self.tokens, self.i = _tokens(source), 0

    def peek(self):
        return self.tokens[self.i][1]

    def advance(self):
        token = self.tokens[self.i]
        self.i += 1
        return token

    def expression(self, depth=0):
        node = self.sum(depth)
        if self.peek() == ":":
            self.advance()
            args = [node, self.sum(depth)]
            if self.peek() == ":":
                self.advance()
                args.append(self.sum(depth))
            node = {"op": "range", "args": args}
        return node

    def sum(self, depth):
        node = self.product(depth)
        while self.peek() in ("+", "-"):
            op = OPS[self.advance()[1]]
            node = {"op": op, "args": [node, self.product(depth)]}
        return node

    def product(self, depth):
        node = self.atom(depth)
        while self.peek() in ("*", "/", "\\", ".*", "./"):
            op = OPS[self.advance()[1]]
            node = {"op": op, "args": [node, self.atom(depth)]}
        return node

    def atom(self, depth):
        if depth >= MAX_DEPTH:
            raise ValueError("depth_limit")
        kind, text = self.advance()
        if text in ("+", "-"):
            child = self.atom(depth+1)
            return child if text == "+" else {"op": "neg", "args": [child]}
        if text == "(":
            node = self.expression(depth+1)
            if self.peek() != ")":
                raise ValueError("unbalanced_parentheses")
            self.advance()
        elif kind in ("number", "matrix"):
            rows = literal(text)
            if rows is None:
                raise ValueError("invalid_numeric_literal")
            node = {"op": "literal", "value": rows}
        elif kind == "name":
            node = {"op": "variable", "name": _name(text)}
        else:
            raise ValueError("missing_operand")
        while self.peek() in ("'", ".'"):
            self.advance()
            node = {"op": "transpose", "args": [node]}
        if self.peek() == "(":
            raise ValueError("calls_or_indexing_not_supported")
        return node


def parse_expression(source):
    """Return a JSON-safe syntax tree, without resolving names or doing math."""
    parser = _Parser(source)
    node = parser.expression()
    if parser.peek():
        raise ValueError("trailing_tokens")
    stack = [(node, 1)]
    while stack:
        child, depth = stack.pop()
        if depth > MAX_DEPTH:
            raise ValueError("depth_limit")
        stack.extend((arg, depth+1) for arg in child.get("args", []))
    return node


def parse_program(source):
    """Fail closed on unsupported statements; never return a partial program."""
    if len(source) > MAX_PROGRAM:
        raise ValueError("program_limit")
    items = []
    for line in source.splitlines():
        if line.strip().startswith(("%{", "%}")):
            raise ValueError("block_comments_not_supported")
        line = line.partition("%")[0].strip()
        if not line:
            continue
        match = re.fullmatch(r"([A-Za-z]\w*)\s*=(?!=)(.*)", line, re.ASCII)
        if not match:
            raise ValueError("expected_assignment")
        expression = match[2].strip().removesuffix(";").strip()
        items.append({"name": _name(match[1]), "value": parse_expression(expression)})
        if len(items) > MAX_STATEMENTS:
            raise ValueError("assignment_limit")
    if not items:
        raise ValueError("empty_program")
    return {"schema": SCHEMA, "statements": items}


def _matrix(rows):
    if (type(rows) is not list or not rows or type(rows[0]) is not list or not rows[0]
            or len(rows)*len(rows[0]) > MAX_ELEMENTS
            or any(type(row) is not list or len(row) != len(rows[0]) for row in rows)):
        raise ValueError("invalid_matrix_shape")
    for row in rows:
        for x in row:
            if type(x) not in (int, float) or (type(x) is int and abs(x) > 2**53) or not math.isfinite(x):
                raise ValueError("nonfinite_or_inexact_value")
    return [[float(x) for x in row] for row in rows]


def _shape(a):
    return len(a), len(a[0])


def _scalar(a):
    if _shape(a) != (1, 1):
        raise ValueError("expected_scalar")
    return a[0][0]


def _range(args):
    start, stop = _scalar(args[0]), _scalar(args[-1])
    step = _scalar(args[1]) if len(args) == 3 else 1.0
    if step == 0:
        raise ValueError("zero_stride")
    span = (stop-start) / step
    if not math.isfinite(span) or span >= MAX_ELEMENTS:
        raise ValueError("range_limit")
    if span < 0:
        raise ValueError("empty_range_not_supported")
    count = math.floor(span + 4*math.ulp(span)) + 1
    if count > MAX_ELEMENTS:
        raise ValueError("range_limit")
    return [[start+i*step for i in range(count)]]


def _solve(a, b):
    """Square dense solve with partial pivoting and multiple right-hand sides."""
    n, m = _shape(a)
    if n != m or len(b) != n:
        raise ValueError("solve_shape_mismatch")
    aug = [x+y for x, y in zip(a, b)]
    scale = max(abs(x) for row in a for x in row)
    for j in range(n):
        pivot = max(range(j, n), key=lambda i: abs(aug[i][j]))
        if abs(aug[pivot][j]) <= n*math.ulp(scale):
            raise ValueError("singular_or_ill_conditioned")
        aug[j], aug[pivot] = aug[pivot], aug[j]
        for i in range(j+1, n):
            factor = aug[i][j] / aug[j][j]
            for k in range(j, len(aug[i])):
                aug[i][k] -= factor*aug[j][k]
    x = [[0.0]*len(b[0]) for _ in range(n)]
    for i in range(n-1, -1, -1):
        for j in range(len(b[0])):
            subtotal = math.fsum(aug[i][k]*x[k][j] for k in range(i+1, n))
            x[i][j] = (aug[i][n+j]-subtotal) / aug[i][i]
    return x


def _element(op, a, b):
    if op == "add":
        return a+b
    if op == "sub":
        return a-b
    if op in ("mul", "element_mul"):
        return a*b
    if b == 0:
        raise ValueError("division_by_zero")
    return a/b


def _binary(op, a, b, charge):
    sa, sb = _shape(a), _shape(b)
    if op == "solve":
        charge(sa[0]**2*(sa[1]+sb[1]))
        return _solve(a, b)
    if op == "mul" and (1, 1) not in (sa, sb):
        if sa[1] != sb[0] or sa[0]*sb[1] > MAX_ELEMENTS:
            raise ValueError("product_shape_mismatch")
        charge(sa[0]*sa[1]*sb[1])
        columns = list(zip(*b))
        return [[math.fsum(x*y for x, y in zip(row, col)) for col in columns] for row in a]
    if op == "div" and sb != (1, 1):
        raise ValueError("right_division_requires_scalar")
    if sa != sb and (1, 1) not in (sa, sb):
        raise ValueError("element_shape_mismatch")
    m, n = sb if sa == (1, 1) else sa
    charge(m*n)
    return [[_element(op, a[0][0] if sa == (1, 1) else a[i][j],
                      b[0][0] if sb == (1, 1) else b[i][j])
             for j in range(n)] for i in range(m)]


def evaluate(program):
    """Interpret a validated AST of a caller-owned data example, never host code."""
    if (type(program) is not dict or set(program) != {"schema", "statements"}
            or program["schema"] != SCHEMA or type(program["statements"]) is not list
            or not 1 <= len(program["statements"]) <= MAX_STATEMENTS):
        raise ValueError("invalid_numeric_program")
    env, budget = {}, MAX_WORK

    def charge(units):
        nonlocal budget
        budget -= units
        if budget < 0:
            raise ValueError("work_limit")

    def visit(node, depth):
        charge(1)
        if depth > MAX_DEPTH or type(node) is not dict or type(node.get("op")) is not str:
            raise ValueError("invalid_numeric_node")
        op = node["op"]
        if op == "literal" and set(node) == {"op", "value"}:
            matrix = _matrix(node["value"])
            charge(len(matrix)*len(matrix[0]))
            return matrix
        if op == "variable" and set(node) == {"op", "name"}:
            name = _name(node["name"])
            if name not in env:
                raise ValueError("unbound_variable")
            return env[name]
        if set(node) != {"op", "args"} or type(node["args"]) is not list:
            raise ValueError("invalid_numeric_node")
        args = node["args"]
        if op in UNARY and len(args) == 1:
            value = visit(args[0], depth+1)
            result = ([list(r) for r in zip(*value)] if op == "transpose"
                      else [[-x for x in row] for row in value])
        elif op == "range" and len(args) in (2, 3):
            result = _range([visit(arg, depth+1) for arg in args])
        elif op in OPS.values() and len(args) == 2:
            result = _binary(op, visit(args[0], depth+1), visit(args[1], depth+1), charge)
        else:
            raise ValueError("unsupported_numeric_node")
        charge(len(result)*len(result[0]))
        return _matrix(result)

    for stmt in program["statements"]:
        if type(stmt) is not dict or set(stmt) != {"name", "value"}:
            raise ValueError("invalid_numeric_assignment")
        lhs = _name(stmt["name"])
        try:
            env[lhs] = visit(stmt["value"], 1)
        except ArithmeticError as exc:
            raise ValueError("numeric_range_error") from exc
    return env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--statement", action="append", required=True,
                        help="One inline real assignment. Repeat in order; no script input.")
    args = parser.parse_args()
    try:
        program = parse_program("\n".join(args.statement))
        result = evaluate(program)
    except ValueError as exc:
        parser.error(str(exc))
    print(json.dumps({"ast": program, "values": result}, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
