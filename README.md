# Painel do carro

Painel de instrumentos para a placa ESP32-2432S028R ("Cheap Yellow Display", tela 320×240 com touch), feito com ESP-IDF 6 e LVGL 9.

A tela tem dois painéis:

- **Esquerda:** imagem do carro, temperatura do motor, combustível, bateria e hodômetro parcial.
- **Direita:** velocímetro em arco, marcha atual e conta-giros com faixa vermelha.

Por enquanto os valores são simulados no loop do `app_main`. Para usar dados reais (OBD-II, CAN ou sensores), chame `dashboard_update(...)` com as leituras.

## Estrutura

| Arquivo | Conteúdo |
|---|---|
| `main/main.c` | interface do painel e loop de atualização |
| `main/img_focus.c` | imagem do carro (bitmap A8 de 120×52 px) |
| `main/lcd.c`, `main/lcd.h` | inicialização do display, backlight e LVGL |
| `main/touch.c`, `main/touch.h` | inicialização do touch XPT2046 |
| `main/hardware.h` | pinos e parâmetros da placa |

## Compilar e gravar

```bash
idf.py build
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

Nas placas antigas, só com micro-USB e driver ILI9341, descomente a linha `CYD_ILI9341` no `CMakeLists.txt` da raiz.

## Créditos

- A inicialização do display e do touch (`lcd.c`, `touch.c`, `hardware.h`) veio do exemplo [limpens/esp32-2432S028R](https://github.com/limpens/esp32-2432S028R), sob licença MIT (veja `LICENSE`).
- A imagem do carro foi gerada a partir do ícone "Ford Focus RS" de Stuart O'Neil, do [Noun Project](https://thenounproject.com).
