"""Build-owned native companion. Parent stdin EOF ends this service."""
import os
import sys
import threading
import uvicorn
from bili_card.config import SETTINGS
from bili_card.service import app

def main():
    if SETTINGS.host != "127.0.0.1" or len(SETTINGS.token) < 32:
        raise RuntimeError("Native service requires loopback and a session token")
    server = uvicorn.Server(uvicorn.Config(app, host=SETTINGS.host, port=SETTINGS.port,
        access_log=False, log_level="warning", loop="asyncio", http="h11", ws="none", lifespan="on", timeout_graceful_shutdown=2))
    def parent():
        # No process-name polling; the launching adapter owns this pipe.
        sys.stdin.readline()
        server.should_exit = True
    threading.Thread(target=parent, daemon=True, name="native-parent-lifetime").start()
    server.run()
if __name__ == "__main__":
    main()
