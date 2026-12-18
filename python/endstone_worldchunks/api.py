"""Typed client for the native, versioned WorldChunks API.

The supported CommandSenderWrapper captures synchronous replies from the loaded
provider. No native library is loaded through ctypes. Never block the server
thread waiting for readiness: poll a ticket from an Endstone scheduled task.
"""
from __future__ import annotations

from dataclasses import dataclass
import json
import math
import re
import threading
import uuid

API_VERSION = 1
MAX_REQUEST_BYTES = 8192
_IDENTIFIER = re.compile(r"[A-Za-z0-9_:.-]{1,64}\Z")


class WorldChunksError(RuntimeError):
    def __init__(self, code: str, message: str):
        self.code = code
        super().__init__(message)


def _identifier(value, field):
    if not isinstance(value, str) or not _IDENTIFIER.fullmatch(value):
        raise WorldChunksError("invalid_request", f"{field} requires 1..64 letters, digits, _, :, - or .")
    return value


def _integer(value, field, low, high):
    if type(value) is not int or not low <= value <= high:
        raise WorldChunksError("invalid_request", f"{field} must be an integer in {low}..{high}")
    return value


def block_to_chunk(value: int | float) -> int:
    if type(value) not in (int, float):
        raise WorldChunksError("invalid_request", "Block coordinates must be finite numbers")
    try:
        if not math.isfinite(value):
            raise ValueError("not finite")
        return _integer(math.floor(value / 16), "chunk coordinate", -1874999, 1874999)
    except (ValueError, OverflowError) as error:
        raise WorldChunksError("invalid_request", "Block coordinate is outside the supported world border") from error


def _dimension(value):
    aliases = {"overworld": "Overworld", "nether": "Nether", "the_end": "TheEnd", "theend": "TheEnd", "end": "TheEnd"}
    if not isinstance(value, str) or not value or len(value) > 64:
        raise WorldChunksError("invalid_request", "dimension must be a non-empty string")
    return aliases.get(value.lower().removeprefix("minecraft:"), value)


def _released(value):
    if not isinstance(value, dict) or type(value.get("released")) is not bool:
        raise WorldChunksError("protocol_error", "Malformed release response")
    return value["released"]


@dataclass(frozen=True)
class ChunkInfo:
    dimension: str
    x: int
    z: int
    resident: bool
    ready: bool
    state: int | None
    api_tickets: int
    denied: bool
    optimizer_denied: bool
    retained_by_ticking: bool
    protected: bool
    retained_by_prefetch: bool = False

    @classmethod
    def parse(cls, value):
        try:
            for key in ("resident", "ready", "denied", "optimizer_denied", "retained_by_ticking", "protected"):
                if type(value[key]) is not bool:
                    raise TypeError(key)
            for key in ("x", "z", "api_tickets"):
                if type(value[key]) is not int:
                    raise TypeError(key)
            if not isinstance(value["dimension"], str) or value.get("state") is not None and type(value["state"]) is not int:
                raise TypeError("dimension or state")
            prefetched = value.get("retained_by_prefetch", False)
            if type(prefetched) is not bool:
                raise TypeError("retained_by_prefetch")
            return cls(value["dimension"], value["x"], value["z"], value["resident"], value["ready"],
                       value.get("state"), value["api_tickets"], value["denied"], value["optimizer_denied"],
                       value["retained_by_ticking"], value["protected"], prefetched)
        except (KeyError, TypeError) as error:
            raise WorldChunksError("protocol_error", "Malformed chunk response") from error


@dataclass(frozen=True)
class TicketInfo:
    owner: str
    id: str
    dimension: str
    x: int
    z: int
    remaining_ticks: int
    resident: bool
    ready: bool

    @classmethod
    def parse(cls, value):
        try:
            for key in ("owner", "id", "dimension"):
                if not isinstance(value[key], str):
                    raise TypeError(key)
            for key in ("x", "z", "remaining_ticks"):
                if type(value[key]) is not int:
                    raise TypeError(key)
            for key in ("resident", "ready"):
                if type(value[key]) is not bool:
                    raise TypeError(key)
            return cls(**{key: value[key] for key in cls.__dataclass_fields__})
        except (KeyError, TypeError) as error:
            raise WorldChunksError("protocol_error", "Malformed ticket response") from error


class WorldChunks:
    def __init__(self, plugin):
        self.plugin = plugin
        self.owner = _identifier(plugin.name, "owner")
        # Construct in on_enable or another primary-thread callback. Embedders
        # need not use Python's threading.main_thread() for the Bedrock thread.
        self._thread_id = threading.get_ident()

    def request(self, operation: str, **fields):
        if threading.get_ident() != self._thread_id:
            raise WorldChunksError("wrong_thread", "Schedule API calls on the primary server thread")
        provider = self.plugin.server.plugin_manager.get_plugin("worldchunks")
        if provider is None or not provider.is_enabled:
            raise WorldChunksError("not_available", "WorldChunks is not enabled")
        request_id = uuid.uuid4().hex
        request = {**fields, "api": API_VERSION, "op": _identifier(operation, "op"),
                   "owner": self.owner, "request_id": request_id}
        try:
            payload = json.dumps(request, ensure_ascii=True, allow_nan=False, separators=(",", ":")).encode("utf-8")
        except (ValueError, TypeError) as error:
            raise WorldChunksError("invalid_request", str(error)) from error
        if len(payload) > MAX_REQUEST_BYTES:
            raise WorldChunksError("invalid_request", "Request exceeds 8192 bytes")
        from endstone.command import CommandSenderWrapper
        messages, errors = [], []
        sender = CommandSenderWrapper(self.plugin.server.command_sender, messages.append, errors.append)
        dispatched = self.plugin.server.dispatch_command(sender, "wc api " + payload.hex())
        if errors:
            raise WorldChunksError("native_error", "; ".join(map(str, errors)))
        responses = []
        for message in messages:
            text = str(message)
            if text.startswith("WORLDCHUNKS_API "):
                try:
                    response = json.loads(text.removeprefix("WORLDCHUNKS_API "))
                except (ValueError, TypeError) as error:
                    raise WorldChunksError("protocol_error", "Malformed API JSON response") from error
                if isinstance(response, dict) and response.get("request_id") == request_id:
                    responses.append(response)
        if not dispatched or len(responses) != 1:
            raise WorldChunksError("protocol_error", "WorldChunks did not return one matching API response")
        response = responses[0]
        if type(response.get("api")) is not int or response["api"] != API_VERSION or type(response.get("ok")) is not bool:
            raise WorldChunksError("protocol_error", "Unsupported API response")
        if not response["ok"]:
            error = response.get("error", {})
            if not isinstance(error, dict) or not isinstance(error.get("code"), str) or not isinstance(error.get("message"), str):
                raise WorldChunksError("protocol_error", "Malformed API error response")
            raise WorldChunksError(error["code"], error["message"])
        if "result" not in response:
            raise WorldChunksError("protocol_error", "Missing API result")
        return response["result"]

    def capabilities(self):
        return self.request("capabilities")

    def status(self):
        return self.request("status")

    def inspect(self, dimension, x: int, z: int) -> ChunkInfo:
        return ChunkInfo.parse(self.request("chunk.inspect", dimension=_dimension(dimension),
            x=_integer(x, "x", -1874999, 1874999), z=_integer(z, "z", -1874999, 1874999)))

    def inspect_block(self, dimension, x: int | float, z: int | float) -> ChunkInfo:
        return self.inspect(dimension, block_to_chunk(x), block_to_chunk(z))

    def load_chunk(self, dimension, x: int, z: int, *, ticket_id: str | None = None, ticks: int = 1200) -> ChunkTicket:
        ticket_id = _identifier(ticket_id if ticket_id is not None else uuid.uuid4().hex, "id")
        value = self.request("ticket.acquire", id=ticket_id, dimension=_dimension(dimension),
            x=_integer(x, "x", -1874999, 1874999), z=_integer(z, "z", -1874999, 1874999),
            ticks=_integer(ticks, "ticks", 1, 72000))
        info = TicketInfo.parse(value)
        return ChunkTicket(self, info.id)

    def ticket_info(self, ticket_id: str) -> TicketInfo:
        return TicketInfo.parse(self.request("ticket.get", id=_identifier(ticket_id, "id")))

    def renew_ticket(self, ticket_id: str, ticks: int = 1200) -> TicketInfo:
        return TicketInfo.parse(self.request("ticket.renew", id=_identifier(ticket_id, "id"),
                                            ticks=_integer(ticks, "ticks", 1, 72000)))

    def release_ticket(self, ticket_id: str) -> bool:
        return _released(self.request("ticket.release", id=_identifier(ticket_id, "id")))

    def tickets(self) -> list[TicketInfo]:
        values = self.request("ticket.list")
        if not isinstance(values, list):
            raise WorldChunksError("protocol_error", "Malformed ticket list")
        return [TicketInfo.parse(value) for value in values]

    def protect(self, dimension, x1: int, z1: int, x2: int, z2: int, *, protection_id: str | None = None,
                ticks: int = 1200) -> Protection:
        protection_id = _identifier(protection_id if protection_id is not None else uuid.uuid4().hex, "id")
        fields = {key: _integer(value, key, -1874999, 1874999) for key, value in
                  (("x1", x1), ("z1", z1), ("x2", x2), ("z2", z2))}
        fields.update(id=protection_id, dimension=_dimension(dimension), ticks=_integer(ticks, "ticks", 1, 72000))
        self.request("protection.acquire", **fields)
        return Protection(self, fields)

    def release_protection(self, protection_id: str) -> bool:
        return _released(self.request("protection.release", id=_identifier(protection_id, "id")))

    def protections(self):
        return self.request("protection.list")

    def release_all(self):
        """Release all API tickets and protections owned by this plugin."""
        return self.request("owner.release")

    def retention(self):
        return self.request("retention.get")

    def configure_retention(self, **settings):
        """Atomically validate, apply and save retention settings through the optimizer."""
        return self.request("retention.configure", settings=settings)

    def cleanup(self):
        return self.request("cleanup.run")


class ChunkTicket:
    def __init__(self, client: WorldChunks, ticket_id: str):
        self.client, self.id, self.closed = client, ticket_id, False

    @property
    def info(self) -> TicketInfo:
        if self.closed:
            raise WorldChunksError("not_found", "Ticket handle is closed")
        return self.client.ticket_info(self.id)

    @property
    def ready(self) -> bool:
        return self.info.ready

    def renew(self, ticks: int = 1200) -> TicketInfo:
        if self.closed:
            raise WorldChunksError("not_found", "Ticket handle is closed")
        return self.client.renew_ticket(self.id, ticks)

    def close(self) -> bool:
        if self.closed:
            return False
        released = self.client.release_ticket(self.id)
        self.closed = True
        return released

    def __enter__(self):
        return self

    def __exit__(self, kind, value, traceback):
        try:
            self.close()
        except WorldChunksError:
            if kind is None:
                raise


class Protection:
    def __init__(self, client: WorldChunks, fields):
        self.client, self.fields, self.closed = client, fields, False
        self.id = fields["id"]

    def renew(self, ticks: int = 1200):
        if self.closed:
            raise WorldChunksError("not_found", "Protection handle is closed")
        self.fields["ticks"] = _integer(ticks, "ticks", 1, 72000)
        return self.client.request("protection.acquire", **self.fields)

    def close(self) -> bool:
        if self.closed:
            return False
        released = self.client.release_protection(self.id)
        self.closed = True
        return released

    def __enter__(self):
        return self

    def __exit__(self, kind, value, traceback):
        try:
            self.close()
        except WorldChunksError:
            if kind is None:
                raise
