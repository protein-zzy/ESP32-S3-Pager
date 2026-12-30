"""Provision one pager via UART0. No credentials are written on the PC."""
import getpass
import json
import re
import sys
import time
from urllib.parse import urlsplit
import ipaddress
import serial
from serial.tools import list_ports

def payload(ssid, password, base, token):
    base = base.rstrip('/')
    u = urlsplit(base)
    if u.scheme != 'http' or u.username or u.password or u.path or u.query or u.fragment or len(base)>119:
        raise ValueError("请填写局域网 HTTP 地址，不带路径或账号")
    addr = ipaddress.IPv4Address(u.hostname)
    if not any(addr in ipaddress.ip_network(x) for x in ('192.168.0.0/16','10.0.0.0/8','172.16.0.0/12')) or not (u.port or 80):
        raise ValueError("请使用内网 IPv4 地址")
    if not 1 <= len(ssid.encode()) <= 32 or len(password.encode()) > 63 or '\0' in ssid+password:
        raise ValueError("Wi-Fi 名称或密码长度错误")
    if not re.fullmatch('[0-9a-f]{48}',token):
        raise ValueError("请填写 48 位 ESP32 设备密钥")
    return (json.dumps({'ssid':ssid,'pass':password,'base':base,'token':token},
                       ensure_ascii=False)+'\n').encode()

def main():
    if len(sys.argv)!=2:
        for p in list_ports.comports():
            print(p.device,p.description)
        raise SystemExit("用法 python setup.py COM端口号")
    data=payload(input('2.4 GHz Wi-Fi 名称 > '),getpass.getpass('Wi-Fi 密码 > '),
                 input('服务器根地址（含 http:// 和端口） > ').strip(),
                 getpass.getpass('ESP32 设备密钥 > ').strip())
    with serial.Serial(sys.argv[1],115200,timeout=1) as port:
        port.dtr=False
        port.rts=False
        print('等待配置模式。如已配置，按住上、下两键再按复位，屏幕显示 USB 配置后松开。')
        deadline=time.monotonic()+50
        sent=False
        while time.monotonic()<deadline:
            line=port.readline()
            if b'BB_READY' in line and not sent:
                port.write(data)
                port.flush()
                sent=True
            if b'BB_SAVED' in line and sent:
                print('配置已保存。设备将自动重启。')
                return
            if b'BB_INVALID' in line:
                raise SystemExit('设备拒绝该配置')
        raise SystemExit('没有收到保存确认，请检查 UART0 端口及配置模式')
if __name__=='__main__':
    main()
