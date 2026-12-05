from openpyxl import Workbook
from openpyxl.utils import get_column_letter

# 2026-11-29 定稿：
#   模板：标题 + 表头（星期一~五）+ 第一节~第七节 + 课后服务一/二，
#         中间用 眼保健操/大课间/午休/下午大课间 整行合并当分隔。
#   标签统一写**中文数字**（第一节），跟学校真表一致；解析器两种都认。
#   测试文件故意只写一部分（第一~三节 + 课后服务二），验证"缺失行会被清空"。

DAYS = ["星期一", "星期二", "星期三", "星期四", "星期五"]
SAMPLE = ["语文", "数学", "英语", "物理", "化学", "道法", "历史", "地理", "生物", "体育"]

FULL = [
    ("第一节", False), ("第二节", False), ("眼保健操", True),
    ("第三节", False), ("大课间", True), ("第四节", False), ("午休", True),
    ("第五节", False), ("第六节", False), ("下午大课间", True),
    ("第七节", False), ("课后服务一", False), ("课后服务二", False),
]
PARTIAL = [
    ("第一节", False), ("第二节", False), ("第三节", False), ("课后服务二", False),
]


def build(path, rows, with_data):
    wb = Workbook()
    ws = wb.active
    ws.title = "课程表"
    ws.merge_cells("A1:F1")
    ws["A1"] = "九年级13班课程表"
    ws["A2"] = "时间 / 节次"
    for i, d in enumerate(DAYS):
        ws.cell(row=2, column=2 + i, value=d)

    r = 3
    k = 0
    for label, merged in rows:
        ws.cell(row=r, column=1, value=label)
        if merged:
            ws.merge_cells(start_row=r, start_column=1, end_row=r, end_column=6)
        elif with_data:
            for d in range(5):
                ws.cell(row=r, column=2 + d, value=SAMPLE[(k + d) % len(SAMPLE)])
            k += 1
        r += 1
    ws.column_dimensions["A"].width = 14
    for i in range(5):
        ws.column_dimensions[get_column_letter(2 + i)].width = 12
    wb.save(path)
    print("saved", path)


build(r"D:/aab/test_full.xlsx", FULL, True)
build(r"D:/aab/test_import.xlsx", PARTIAL, True)
build(r"C:/Users/Administrator/Desktop/九年级13班课程表（规范版）.xlsx", FULL, False)
