# Painel do carro

Painel de instrumentos para a placa ESP32-2432S028R ("Cheap Yellow Display", tela 320×240 com touch), feito com ESP-IDF 6 e LVGL 9.

São quatro páginas; arraste o dedo para o lado para trocar (as bolinhas no rodapé mostram em qual você está):

1. **Painel principal**
   - **Esquerda:** logo, temperatura do motor e do óleo, bateria e hodômetro parcial.
   - **Direita:** velocímetro em arco, marcha atual e conta-giros com faixa vermelha. A engrenagem no canto superior direito abre as configurações.
2. **Turbo e admissão:** manômetro do turbo (pressão relativa no coletor, de -1 a +1,5 bar) com o pico da viagem, carga do motor, pressão absoluta no coletor, pedal do acelerador, borboleta, fluxo de ar, temperatura do ar admitido, pressão atmosférica e pressão antes da borboleta.
3. **Motor:** água, óleo, pressão do óleo, carga, avanço de ignição e sonda lambda, cada um com barra colorida pela faixa de operação.
4. **Viagem:** distância, tempo, velocidade média e máxima, rotação máxima, turbo máximo, temperatura externa e quantidade de códigos de falha. O botão **ZERAR** recomeça a viagem (trocar o modo dos dados também zera).

Valor que a fonte não informa aparece como `--`.

## Fonte dos dados

Escolhida na tela de configurações e salva na flash:

| Modo | De onde vêm os dados |
|---|---|
| **Demo** | dados fictícios gerados na própria placa (no painel aparece "DEMO") |
| **Placa** | outra placa enviando, via Bluetooth SPP, linhas CSV separadas por `;` no formato do log de exemplo |
| **ELM327** | adaptador OBD-II ELM327 via Bluetooth (ver os PIDs abaixo) e tensão da bateria (`ATRV`) |

Nos modos Placa e ELM327, toque em **Procurar** e escolha o dispositivo na lista. O PIN de pareamento é `1234`. A cor da engrenagem mostra o estado: cinza = desconectado, azul = conectando, laranja = conectado sem dados, verde = recebendo.

### O que cada fonte informa

| Dado | Coluna do CSV | PID OBD-II (ELM327) |
|---|---|---|
| Velocidade, rotação | `Speed`, `Revs` | 0D, 0C (toda rodada) |
| Marcha | `GearB` | não existe no OBD-II padrão |
| Água, óleo | `Coolant`, `OilTemp` | 05, 5C |
| Pressão no coletor | `IntakeAirPress` (mbar) | 0B |
| Pressão atmosférica | `AtmosphPress` (mbar) | 33 |
| Pressão antes da borboleta | `Turbopress` (mbar) | — |
| Temperatura do ar admitido | `AirManifold` | 0F |
| Fluxo de ar | `AirFlow` (kg/h, convertido para g/s) | 10 |
| Borboleta, pedal | `ThrottleAngle`, `AccelPedalPos` | 11, 49 |
| Carga do motor | — | 04 |
| Temperatura externa | `ExternalTemp` | 46 |
| Sonda lambda | `UpO2Volt` (mV) | 14 |
| Pressão do óleo | `OilPress` (bar) | — |
| Avanço de ignição | `Cyl.1Adv` | 0E |
| Códigos de falha | `Errors` | 01 |
| Bateria | `Battery` | `ATRV` |

No ELM327, a admissão (pressão, borboleta, pedal, fluxo de ar, carga) é lida a cada 3 rodadas e o resto a cada 10, para não atrasar velocidade e rotação. O painel consulta quais PIDs a ECU suporta (0100, 0120, 0140) e não pergunta pelos que ela não tem.

## Estrutura

| Arquivo | Conteúdo |
|---|---|
| `main/main.c` | painel principal, loop de atualização e estatísticas da viagem |
| `main/ui_pages.c` | troca de páginas (tileview) e as páginas Turbo, Motor e Viagem |
| `main/ui_common.c` | cores, fontes e peças de layout compartilhadas |
| `main/ui_settings.c` | tela de configurações: modo dos dados e conexão Bluetooth |
| `main/telemetry.c` | fonte dos dados: demo, leitor do CSV e sessão ELM327 |
| `main/elm327.c` | protocolo ELM327 (comandos AT e PIDs OBD-II) |
| `main/bt_spp.c` | cliente Bluetooth Classic SPP (busca, pareamento, conexão) |
| `main/img_logo.c` | logo Camel Garage (bitmap A8 de 60×60 px) |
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
