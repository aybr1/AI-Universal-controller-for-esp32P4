import panel
import time

status = panel.add(panel.LABEL, "离线面板运行中")
button = panel.add(panel.BUTTON, "计数")
switch = panel.add(panel.SWITCH)
slider = panel.add(panel.SLIDER)
progress = panel.add(panel.PROGRESS)
choice = panel.add(panel.DROPDOWN, "选项一\n选项二")
entry = panel.add(panel.INPUT, "可编辑文本")
log = panel.add(panel.LOG, "面板已启动")
count = 0
print("PANEL_DEMO_READY")
while True:
    event = panel.poll()
    if event:
        widget_id, value = event
        if widget_id == button.id():
            count += 1
            status.set_text("按钮计数: " + str(count))
            progress.set_value(count % 101)
            log.set_text("计数 " + str(count))
        elif widget_id == slider.id():
            progress.set_value(value)
        elif widget_id == choice.id():
            log.set_text("选择 " + str(value))
    if switch.get_value():
        status.set_text("开关已打开; " + entry.get_text())
    time.sleep_ms(30)
