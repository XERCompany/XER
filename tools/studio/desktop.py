"""Standalone XER Studio tools. Launch with python tools/studio/desktop.py."""
import json
from pathlib import Path
import queue
import threading
import time
import tkinter as tk
from tkinter import ttk, filedialog, messagebox, simpledialog
from tkinter.scrolledtext import ScrolledText

import render
import xer

# Label, file pattern, picker type. Outputs are always new paths.
FIELDS = {
    "edit": ("Проект", "*.xerproj", "open"),
    "other": ("Вторая версия", "*.xerproj", "open"),
    "movie": ("Медиафайл", "*", "open"),
    "folder": ("Новая папка", "*", "newdir"),
    "archive": ("Папка пакета", "*", "dir"),
    "db": ("База очереди", "*.sqlite", "db"),
    "target": ("Новый MP4", "*.mp4", "save"),
    "output": ("Новый проект", "*.xerproj", "save"),
    "log": ("Метки эфира", "*.jsonl", "open"),
    "comments": ("Замечания", "*.json", "open"),
    "srt": ("Субтитры", "*.srt", "open"),
    "tempo": ("Карта темпа", "*.json", "open"),
    "pred": ("Оценки модели", "*.json", "open"),
    "catalog": ("Каталог моделей", "*.json", "open"),
    "root": ("Расширения", "*", "dir"),
    "gpu": ("Индекс GPU", "", ""),
    "free": ("Свободно, МиБ", "", ""),
    "reserve": ("Резерв, МиБ", "", ""),
    "hz": ("Ключей в секунду", "", ""),
    "times": ("Секунды через пробел", "", ""),
    "offset": ("Начало версии, с", "", ""),
    "job": ("Номер задания", "", ""),
}

# Arguments prefixed with $ refer to fields. Others are literal CLI arguments.
ACTIONS = {
    "Studio": [
        ("Открыть в XER Editor", "open $edit"),
        ("Проверить монтаж", "inspect $edit"),
        ("Сравнить версии", "diff $edit $other"),
        ("Упаковать медиа", "package $edit $folder"),
        ("Проверить пакет", "verify $archive"),
        ("Проверить субтитры", "captions $srt"),
        ("Огибающая звука", "envelope $movie --hz $hz"),
        ("Метки по темпу", "beats $edit $tempo $output"),
        ("Кадры обложки", "covers $movie $folder $times"),
        ("Создать просмотр", "review $movie $folder"),
        ("Вернуть замечания", "notes $edit $movie $comments $output --offset $offset"),
    ],
    "AI Engine": [
        ("Видеокарты NVIDIA", "devices"),
        ("Подбор по VRAM", "models $catalog --gpu $gpu --reserve $reserve"),
        ("Ручной бюджет", "models $catalog --free $free --reserve $reserve"),
        ("Метки для проверки ИИ", "review-ai $edit $pred $output"),
        ("Спорные результаты", "confidence $pred"),
    ],
    "Render · локально": [
        ("Проверить мастер", "preflight $edit $target"),
        ("Проверить черновик", "preflight $edit $target --profile draft"),
        ("Мастер с фиксацией версий", "add $db $edit $target --pin"),
        ("Паспорт выпуска", "passport $db $job"),
        ("Поставить мастер", "add $db $edit $target"),
        ("Поставить черновик", "add $db $edit $target --profile draft"),
        ("Выполнить всю очередь", "drain $db"),
        ("Восстановить публикацию", "recover $db $job"),
        ("Показать очередь", "jobs $db"),
        ("Выполнить следующее", "work $db"),
        ("Вернуть в очередь", "retry $db $job"),
        ("Контроль выпуска", "qc $movie"),
    ],
    "Live": [
        ("Метки эфира", "live"),
        ("Перенести в проект", "markers $edit $log $output"),
    ],
    "Ecosystem": [
        ("Состав расширений", "extensions $root"),
        ("Возможности FFmpeg", "capabilities"),
    ],
}


class Studio:
    def __init__(self, root):
        self.root = root
        root.title("XER Studio  /  Локальные инструменты")
        root.geometry("960x680")
        root.minsize(760, 520)
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.values = {k: tk.StringVar(root) for k in FIELDS}
        for k,v in dict(db=str(Path.home()/"xer-studio.sqlite"), gpu="0", free="4096",
                        reserve="512", hz="25", times="0 1", offset="0",
                        root=str(render.ROOT/"tools/video_editor/assets/extensions_src")).items():
            self.values[k].set(v)
        self.busy = False
        self.events = queue.Queue()
        self.log = None
        self.result = None
        self.status = tk.StringVar(root, "Выберите действие")
        self.query = tk.StringVar(root)
        root.rowconfigure(0, weight=1)
        root.columnconfigure(1, weight=1)
        sidebar = tk.Frame(root, bg="#142e32", padx=14, pady=18)
        sidebar.grid(row=0, column=0, sticky="nsew")
        tk.Label(sidebar, text="XER  /  STUDIO", font=("Segoe UI",16,"bold"),
                 bg="#142e32", fg="#8ce9ce").pack(anchor="w", pady=(0,16))
        tk.Label(sidebar,text="Поиск команды",bg="#142e32",fg="white").pack(anchor="w")
        self.search = ttk.Entry(sidebar, textvariable=self.query)
        self.search.pack(fill="x", pady=(4,10))
        self.layouts = {}
        self.layout_name = tk.StringVar(root)
        self.layout_box = ttk.Combobox(sidebar, state="readonly", textvariable=self.layout_name)
        self.layout_box.pack(fill="x", pady=(0,4))
        self.layout_box.bind("<<ComboboxSelected>>", self.restore_layout)
        ttk.Button(sidebar,text="Сохранить раскладку",command=self.save_layout).pack(fill="x",pady=(0,10))
        self.nav = tk.Listbox(sidebar, bg="#142e32", fg="#f1f6f5", selectbackground="#226d62",
                              selectforeground="white", width=29, borderwidth=0,
                              highlightthickness=0, font=("Segoe UI",10), exportselection=False)
        self.nav.pack(fill="both",expand=True)
        self.nav.bind("<<ListboxSelect>>", self.select)
        self.query.trace_add("write", self.filter)
        body = ttk.Frame(root, padding=20)
        body.grid(row=0,column=1,sticky="nsew")
        self.heading = ttk.Label(body, font=("Segoe UI",16,"bold"))
        self.heading.pack(anchor="w",pady=(0,14))
        self.form = ttk.Frame(body)
        self.form.pack(fill="x")
        self.form.columnconfigure(1,weight=1)
        bar = ttk.Frame(body)
        bar.pack(fill="x",pady=12)
        self.open_copy = ttk.Button(bar, text="Открыть копию в XER", command=self.launch_copy)
        self.go = ttk.Button(bar,text="Выполнить",command=self.submit)
        self.go.pack(side="left")
        ttk.Button(bar,text="Сохранить JSON",command=self.save).pack(side="right")
        ttk.Label(body, textvariable=self.status).pack(anchor="w",pady=(0,8))
        self.console = ScrolledText(body, width=50, height=12, wrap="word", font=("Consolas",10))
        self.console.pack(expand=True, fill="both")
        self.layout_file = Path.home()/".xer-studio-layouts.json"
        if self.layout_file.is_file():
            try:
                self.layouts = json.loads(self.layout_file.read_text(encoding="utf8"))
                if not isinstance(self.layouts, dict):
                    raise ValueError("Invalid layouts")
            except (OSError, ValueError):
                self.layouts = {}
                self.layout_file = None
                self.status.set("Файл раскладок недоступен. Сохранение отключено")
        self.layout_box.configure(values=list(self.layouts))
        self.filter()
        self.root.after(100, self.poll)

    def save_layout(self):
        if not self.layout_file or self.busy or not self.command:
            return
        name = simpledialog.askstring("Раскладка","Название",parent=self.root)
        if not name or not name.strip():
            return
        name = name.strip()
        if name in self.layouts and not messagebox.askyesno("Раскладка","Обновить раскладку?"):
            return
        # Paths, user data and render settings never enter the layout file.
        data = dict(query=self.query.get(), command=self.command,
                    width=self.root.winfo_width(), height=self.root.winfo_height())
        layouts = {**self.layouts, name: data}
        import tempfile
        try:
            with tempfile.NamedTemporaryFile("w", dir=self.layout_file.parent,
                    encoding="utf8", delete=False) as f:
                json.dump(layouts, f, ensure_ascii=False)
            Path(f.name).replace(self.layout_file)
        except OSError as error:
            messagebox.showerror("XER",str(error))
            return
        self.layouts = layouts
        self.layout_box.configure(values=list(self.layouts))
        self.layout_name.set(name)
        self.status.set("Раскладка сохранена")

    def restore_layout(self, *_):
        if self.busy:
            return
        data = self.layouts.get(self.layout_name.get())
        try:
            w = min(max(int(data["width"]),760),self.root.winfo_screenwidth())
            h = min(max(int(data["height"]),520),self.root.winfo_screenheight())
            self.root.geometry(f"{w}x{h}")
            self.query.set(data["query"])
            for i, item in enumerate(self.items):
                if item and item[1] == data["command"]:
                    self.nav.selection_clear(0,"end")
                    self.nav.selection_set(i)
                    self.nav.see(i)
                    self.select()
                    return
            self.status.set("Команда больше недоступна")
        except (KeyError, TypeError, ValueError, OverflowError):
            self.status.set("Некорректная раскладка")

    def filter(self, *_):
        self.nav.delete(0, "end")
        self.items = []
        for group, actions in ACTIONS.items():
            matches = [(n,c) for n,c in actions if self.query.get().casefold() in (group+" "+n+" "+c).casefold()]
            if not matches:
                continue
            self.nav.insert("end",group)
            self.nav.itemconfig("end",fg="#8ce9ce")
            self.items.append(None)
            for name, command in matches:
                self.nav.insert("end","   "+name)
                self.items.append((name,command))
        if self.items:
            self.nav.selection_set(1)
            self.select()
        else:
            self.command = ""
            self.heading.configure(text="Совпадений нет")
            for child in self.form.winfo_children():
                child.destroy()

    def select(self, *_):
        idx = self.nav.curselection()
        if not idx:
            return
        if self.items[idx[0]] is None:
            self.nav.selection_clear(0, "end")
            self.nav.selection_set(idx[0]+1)
            idx = self.nav.curselection()
        name, self.command = self.items[idx[0]]
        self.heading.configure(text=name)
        for widget in self.form.winfo_children():
            widget.destroy()
        if self.command == "live":
            ttk.Label(self.form,text="Запустите таймер одновременно с записью. Метки сохраняются в JSONL.").grid()
            self.label = ttk.Entry(self.form)
            self.label.grid(sticky="ew",pady=6)
            ttk.Button(self.form,text="Метка сейчас", command=self.mark).grid(sticky="w")
        for row, key in enumerate(x[1:] for x in self.command.split() if x.startswith("$")):
            label, _, kind = FIELDS[key]
            ttk.Label(self.form,text=label).grid(row=row,column=0,sticky="w",pady=5)
            ttk.Entry(self.form,textvariable=self.values[key]).grid(row=row,column=1,sticky="ew",padx=6)
            if kind:
                ttk.Button(self.form,text="Обзор",command=lambda k=key:self.pick(k)).grid(row=row,column=2)
        self.go.configure(text=("Остановить" if self.log else "Запустить таймер")
                          if self.command=="live" else "Выполнить")

    def pick(self, key):
        label, pattern, kind = FIELDS[key]
        if kind == "dir":
            path = filedialog.askdirectory(title=label)
        elif kind == "newdir":
            base = filedialog.askdirectory(title="Родительская папка")
            path = str(Path(base)/("XER-"+time.strftime("%Y%m%d-%H%M%S"))) if base else ""
        elif kind == "open":
            path = filedialog.askopenfilename(title=label,filetypes=[(label,pattern),("Все","*")])
        else:
            path = filedialog.asksaveasfilename(title=label,defaultextension=pattern[1:],confirmoverwrite=False)
        if path:
            self.values[key].set(path)

    def mark(self):
        if not self.log:
            return
        mark = dict(time=round(time.monotonic()-self.start,3),name=self.label.get().strip() or "Метка")
        print(json.dumps(mark,ensure_ascii=False),file=self.log,flush=True)
        self.console.insert("end",str(mark)+"\n")
        self.label.delete(0,"end")

    def launch_copy(self):
        try:
            xer.run(["open", self.copy_path])
        except (ValueError, OSError) as exc:
            messagebox.showerror("XER", str(exc))

    def submit(self):
        if self.busy or not self.command:
            return
        if self.command == "live":
            if self.log:
                self.log.close()
                self.log = None
                self.status.set("Журнал сохранён")
            else:
                path = filedialog.asksaveasfilename(defaultextension=".jsonl",confirmoverwrite=False)
                if not path:
                    return
                try:
                    self.log = open(path,"x",encoding="utf8")
                except OSError as exc:
                    messagebox.showerror("XER",str(exc))
                    return
                self.values["log"].set(path)
                self.start = time.monotonic()
                self.status.set("Идёт запись меток")
            self.select()
            return
        args = []
        for t in self.command.split():
            value = self.values[t[1:]].get().strip() if t.startswith("$") else t
            if not value:
                self.status.set("Заполните все поля")
                return
            args.extend(value.split() if t=="$times" else [value])
        self.status.set("Выполняется • "+self.heading.cget("text"))
        self.open_copy.pack_forget()
        self.copy_path = args[-1] if args[0] in ("markers","beats","review-ai") else None
        if args[0] == "notes":
            self.copy_path = args[4]
        self.busy = True
        self.search.state(["disabled"])
        self.nav.configure(state="disabled")
        self.go.state(["disabled"])
        self.result = None
        self.console.delete("1.0","end")
        def work():
            try:
                self.events.put((True,xer.run(args)))
            except (Exception, SystemExit) as error:
                self.events.put((False,str(error) or "Проверьте параметры"))
        threading.Thread(target=work).start()

    def poll(self):
        if not self.events.empty():
            ok, result = self.events.get()
            self.result = result if ok else None
            if ok and self.copy_path:
                self.open_copy.pack(side="left", padx=6)
            self.console.insert("end",json.dumps(result,ensure_ascii=False,indent=2)[:50000])
            self.status.set("Готово • в окне до 50 000 символов" if ok else "Ошибка")
            self.search.state(["!disabled"])
            self.nav.configure(state="normal")
            self.go.state(["!disabled"])
            self.busy = False
        self.root.after(100,self.poll)

    def save(self):
        if self.result is None:
            return
        path = filedialog.asksaveasfilename(defaultextension=".json")
        if path:
            try:
                with open(path,"x",encoding="utf8") as file:
                    json.dump(self.result,file,ensure_ascii=False,indent=2)
            except OSError as exc:
                messagebox.showerror("XER",str(exc))

    def close(self):
        if self.busy:
            self.status.set("Дождитесь окончания текущей операции")
            return
        if self.log:
            self.log.close()
        self.root.destroy()


if __name__ == "__main__":
    root = tk.Tk()
    Studio(root)
    root.mainloop()
