# Painel do carro

Painel de instrumentos para a placa ESP32-2432S028R ("Cheap Yellow Display", tela 320×240 com touch), feito com ESP-IDF 6 e LVGL 9.

A tela tem dois painéis:

- **Esquerda:** imagem do carro, temperatura do motor e do óleo, bateria e hodômetro parcial.
- **Direita:** velocímetro em arco, marcha atual e conta-giros com faixa vermelha. A engrenagem no canto superior direito abre as configurações.

## Fonte dos dados

Escolhida na tela de configurações e salva na flash:

| Modo | De onde vêm os dados |
|---|---|
| **Demo** | dados fictícios gerados na própria placa (no painel aparece "DEMO") |
| **Placa** | outra placa enviando, via Bluetooth SPP, linhas CSV separadas por `;` no formato do log de exemplo |
| **ELM327** | adaptador OBD-II ELM327 via Bluetooth: velocidade, rotação, temperatura da água e do óleo (PIDs 0D, 0C, 05, 5C) e tensão da bateria (`ATRV`) |

Nos modos Placa e ELM327, toque em **Procurar** e escolha o dispositivo na lista. O PIN de pareamento é `1234`. A cor da engrenagem mostra o estado: cinza = desconectado, azul = conectando, laranja = conectado sem dados, verde = recebendo.

## Estrutura

| Arquivo | Conteúdo |
|---|---|
| `main/main.c` | interface do painel e loop de atualização |
| `main/ui_settings.c` | tela de configurações: modo dos dados e conexão Bluetooth |
| `main/telemetry.c` | fonte dos dados: demo, leitor do CSV e sessão ELM327 |
| `main/elm327.c` | protocolo ELM327 (comandos AT e PIDs OBD-II) |
| `main/bt_spp.c` | cliente Bluetooth Classic SPP (busca, pareamento, conexão) |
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
