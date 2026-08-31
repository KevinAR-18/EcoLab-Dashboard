import json
import os
import urllib.error
import urllib.parse
import urllib.request
import tkinter as tk
from tkinter import ttk, messagebox


CONFIG_PATH = os.path.join(os.path.dirname(__file__), "esp32c3_http_client_config.json")


class Esp32Client:
    def __init__(self):
        self.base_url = "http://192.168.1.50"
        self.load_config()

    def load_config(self):
        if not os.path.exists(CONFIG_PATH):
            return
        try:
            with open(CONFIG_PATH, "r", encoding="utf-8") as fh:
                data = json.load(fh)
            self.base_url = data.get("base_url", self.base_url)
        except Exception:
            pass

    def save_config(self):
        data = {"base_url": self.base_url}
        with open(CONFIG_PATH, "w", encoding="utf-8") as fh:
            json.dump(data, fh, indent=2)

    def request_json(self, path, method="GET"):
        url = self.base_url.rstrip("/") + path
        req = urllib.request.Request(url, method=method)
        with urllib.request.urlopen(req, timeout=5) as resp:
            return json.loads(resp.read().decode("utf-8"))


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("ESP32-C3 Smart Socket HTTP")
        self.geometry("860x560")
        self.minsize(820, 520)
        self.client = Esp32Client()
        self._build_ui()
        self.after(1000, self.refresh_status)

    def _build_ui(self):
        top = ttk.Frame(self, padding=12)
        top.pack(fill="x")

        ttk.Label(top, text="ESP32 Base URL").pack(side="left")
        self.url_var = tk.StringVar(value=self.client.base_url)
        ttk.Entry(top, textvariable=self.url_var, width=32).pack(side="left", padx=8)
        ttk.Button(top, text="Connect", command=self.on_connect).pack(side="left")
        ttk.Button(top, text="Refresh", command=self.refresh_status).pack(side="left", padx=6)

        controls = ttk.LabelFrame(self, text="Control", padding=12)
        controls.pack(fill="x", padx=12, pady=6)

        ttk.Button(controls, text="Relay ON", command=lambda: self.set_relay("on")).pack(side="left")
        ttk.Button(controls, text="Relay OFF", command=lambda: self.set_relay("off")).pack(side="left", padx=6)

        self.timer_var = tk.StringVar()
        ttk.Entry(controls, textvariable=self.timer_var, width=12).pack(side="left", padx=(20, 6))
        ttk.Button(controls, text="Start Timer", command=self.start_timer).pack(side="left")
        ttk.Button(controls, text="Cancel Timer", command=self.cancel_timer).pack(side="left", padx=6)

        self.start_var = tk.StringVar()
        self.stop_var = tk.StringVar()
        self.mode_var = tk.StringVar(value="daily")
        ttk.Entry(controls, textvariable=self.start_var, width=10).pack(side="left", padx=(20, 6))
        ttk.Entry(controls, textvariable=self.stop_var, width=10).pack(side="left", padx=6)
        ttk.Combobox(controls, textvariable=self.mode_var, values=["daily", "onetime"], width=10, state="readonly").pack(side="left", padx=6)
        ttk.Button(controls, text="Set Schedule", command=self.set_schedule).pack(side="left")
        ttk.Button(controls, text="Clear Schedule", command=self.clear_schedule).pack(side="left", padx=6)

        status = ttk.LabelFrame(self, text="Status", padding=12)
        status.pack(fill="both", expand=True, padx=12, pady=6)

        self.status_text = tk.Text(status, height=20, wrap="word")
        self.status_text.pack(fill="both", expand=True)

    def on_connect(self):
        self.client.base_url = self.url_var.get().strip()
        self.client.save_config()
        self.refresh_status()

    def call(self, path):
        try:
            return self.client.request_json(path)
        except (urllib.error.URLError, TimeoutError, OSError) as exc:
            messagebox.showerror("Connection Error", str(exc))
            return None
        except Exception as exc:
            messagebox.showerror("Error", str(exc))
            return None

    def set_relay(self, state):
        self.call(f"/api/control?state={urllib.parse.quote(state)}")
        self.refresh_status()

    def start_timer(self):
        seconds = self.timer_var.get().strip()
        if not seconds:
            return
        self.call(f"/api/timer?seconds={urllib.parse.quote(seconds)}")
        self.refresh_status()

    def cancel_timer(self):
        self.call("/api/timer/cancel")
        self.refresh_status()

    def set_schedule(self):
        start = self.start_var.get().strip()
        stop = self.stop_var.get().strip()
        mode = self.mode_var.get().strip()
        query = urllib.parse.urlencode({"start": start, "stop": stop, "mode": mode})
        self.call(f"/api/schedule/set?{query}")
        self.refresh_status()

    def clear_schedule(self):
        self.call("/api/schedule/clear")
        self.refresh_status()

    def refresh_status(self):
        data = self.call("/api/status")
        if not data:
            self.after(2000, self.refresh_status)
            return

        lines = [
            f"Base URL       : {self.client.base_url}",
            f"IP             : {data.get('ip', '-')}",
            f"Relay          : {data.get('relay_state', '-')}",
            f"Timer Active   : {data.get('timer_active', False)}",
            f"Timer Remaining: {data.get('timer_remaining', 0)} s",
            f"Schedule Mode  : {data.get('schedule_mode', '-')}",
            f"Schedule Start : {data.get('schedule_start', '-')}",
            f"Schedule Stop  : {data.get('schedule_stop', '-')}",
            f"Voltage        : {data.get('voltage', '-') } V",
            f"Current        : {data.get('current', '-') } A",
            f"Power          : {data.get('power', '-') } W",
            f"Energy         : {data.get('energy', '-') } kWh",
            f"Frequency      : {data.get('frequency', '-') } Hz",
            f"PF             : {data.get('pf', '-') }",
            f"NTP Synced     : {data.get('ntp_synced', False)}",
            f"PZEM Error     : {data.get('pzem_error', False)}",
            f"Datetime       : {data.get('datetime', '-')}",
        ]
        self.status_text.delete("1.0", "end")
        self.status_text.insert("1.0", "\n".join(lines))
        self.after(2000, self.refresh_status)


if __name__ == "__main__":
    App().mainloop()
