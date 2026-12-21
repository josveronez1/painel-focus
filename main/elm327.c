#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#include "elm327.h"

/* PIDs do modo 01 (SAE J1979) */
#define PID_SUPPORTED   0x00   /* bitmap dos PIDs 01..20 (0x20 e 0x40: os seguintes) */
#define PID_STATUS      0x01   /* A & 0x7F = códigos de falha guardados */
#define PID_LOAD        0x04   /* A * 100 / 255 % */
#define PID_COOLANT     0x05   /* A - 40 °C */
#define PID_MAP         0x0B   /* A kPa absoluto */
#define PID_RPM         0x0C   /* (256A + B) / 4 */
#define PID_SPEED       0x0D   /* A km/h */
#define PID_ADVANCE     0x0E   /* A / 2 - 64 graus */
#define PID_INTAKE      0x0F   /* A - 40 °C */
#define PID_MAF         0x10   /* (256A + B) / 100 g/s */
#define PID_THROTTLE    0x11   /* A * 100 / 255 % */
#define PID_O2_B1S1     0x14   /* A / 200 V */
#define PID_BARO        0x33   /* A kPa */
#define PID_AMBIENT     0x46   /* A - 40 °C */
#define PID_PEDAL       0x49   /* A * 100 / 255 % */
#define PID_OIL_TEMP    0x5C   /* A - 40 °C (muitos carros não informam) */

#define TIMEOUT_AT_MS        1500
#define TIMEOUT_RESET_MS     3000
#define TIMEOUT_SEARCH_MS   15000   /* a 1ª consulta faz o ELM procurar o protocolo do carro */
#define TIMEOUT_PID_MS       1500

#define MAX_TIMEOUTS_IN_ROW  5      /* tantas consultas sem resposta = ELM327 travou */
#define MAX_NO_DATA          3      /* "NO DATA" seguidos sem nunca ter lido = carro não tem esse PID */
#define MAX_EMPTY_ROUNDS     20     /* rodadas seguidas sem velocidade/rotação = recomeçar (motor
                                     * desligado, partida derrubou o barramento...) */
#define MID_EVERY            3      /* admissão: 1 a cada 3 rodadas */
#define SLOW_EVERY           10     /* temperaturas, sonda, falhas e tensão: 1 a cada 10 rodadas */

#define RESP_SIZE 256

/* Converte um caractere hexadecimal; -1 se não for */
static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)toupper((unsigned char)c);
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int elm327_parse_pid(const char *resp, uint8_t pid, uint8_t *out, int max)
{
    /* Procura, linha a linha, uma que comece com "41<pid>" (ignorando espaços) */
    const char *p = resp;
    while (*p) {
        char line[96];
        int n = 0;
        while (*p && *p != '\r' && *p != '\n') {
            if (!isspace((unsigned char)*p) && n < (int)sizeof(line) - 1) line[n++] = (char)toupper((unsigned char)*p);
            p++;
        }
        line[n] = '\0';
        while (*p == '\r' || *p == '\n') p++;

        /* Com ATH1 pode vir um cabeçalho CAN antes ("7E8 03 41 0D 3C"): acha "41xx" na linha */
        char want[5];
        snprintf(want, sizeof(want), "41%02X", pid);
        const char *hit = strstr(line, want);
        if (!hit) continue;

        const char *d = hit + 4;
        int count = 0;
        while (count < max && hexval(d[0]) >= 0 && hexval(d[1]) >= 0) {
            out[count++] = (uint8_t)(hexval(d[0]) * 16 + hexval(d[1]));
            d += 2;
        }
        if (count > 0) return count;
    }
    return 0;
}

static bool contains(const char *s, const char *what)
{
    return strstr(s, what) != NULL;
}

/* Envia um comando e espera o '>' ; devolve o tamanho da resposta ou -1 */
static int command(const elm327_io_t *io, const char *cmd, char *resp, uint32_t timeout_ms)
{
    io->send(cmd);
    int n = io->read_prompt(resp, RESP_SIZE, timeout_ms);
    io->raw(cmd, n < 0 ? "(sem resposta)" : resp);
    return n;
}

/* Bitmaps das respostas a 0100, 0120 e 0140: bit de cada PID 01..60 suportado pela ECU */
#define SUPPORTED_BLOCKS 3
static uint32_t s_supported[SUPPORTED_BLOCKS];
static bool     s_supported_read[SUPPORTED_BLOCKS];

static bool pid_supported(uint8_t pid)
{
    if (pid < 0x01) return true;
    int blk = (pid - 1) / 32;
    /* Fora dos bitmaps lidos: descobre pelo NO DATA */
    if (blk >= SUPPORTED_BLOCKS || !s_supported_read[blk]) return true;
    return (s_supported[blk] >> (31 - (pid - 1) % 32)) & 1;
}

/* Junta o bitmap de todas as ECUs que responderam (motor, câmbio...). false = nenhuma */
static bool parse_supported(const char *resp, uint8_t pid, uint32_t *out)
{
    *out = 0;
    bool any_ecu = false;
    for (const char *line = resp; *line; ) {
        const char *end = line + strcspn(line, "\r\n");
        char one[96];
        size_t len = (size_t)(end - line) < sizeof(one) - 1 ? (size_t)(end - line) : sizeof(one) - 1;
        memcpy(one, line, len);
        one[len] = '\0';
        uint8_t b[4];
        if (elm327_parse_pid(one, pid, b, 4) == 4) {
            *out |= ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
            any_ecu = true;
        }
        line = end + strspn(end, "\r\n");
    }
    return any_ecu;
}

static bool init_adapter(const elm327_io_t *io)
{
    char resp[RESP_SIZE];

    io->status("ELM327: reiniciando adaptador...");
    if (command(io, "ATZ", resp, TIMEOUT_RESET_MS) < 0) {
        /* Alguns clones não respondem ao 1º comando: tenta de novo uma vez */
        if (command(io, "ATZ", resp, TIMEOUT_RESET_MS) < 0) {
            io->status("ELM327 nao respondeu ao ATZ");
            return false;
        }
    }

    /* Ajustes; um '?' aqui (comando não suportado pelo clone) não impede de continuar */
    static const char *const setup[] = {
        "ATE0",   /* sem eco */
        "ATL0",   /* sem linefeed extra */
        "ATS0",   /* sem espaços entre os bytes */
        "ATH0",   /* sem cabeçalhos CAN */
        "ATSP0",  /* protocolo automático */
    };
    for (size_t i = 0; i < sizeof(setup) / sizeof(setup[0]); i++) {
        if (!io->keep_running()) return false;
        if (command(io, setup[i], resp, TIMEOUT_AT_MS) < 0) {
            io->status("ELM327 parou de responder");
            return false;
        }
    }

    io->status("ELM327: procurando protocolo do carro...");
    if (command(io, "0100", resp, TIMEOUT_SEARCH_MS) < 0) {
        io->status("Sem resposta do carro (timeout)");
        return false;
    }
    for (int i = 0; i < SUPPORTED_BLOCKS; i++) s_supported_read[i] = false;
    if (!parse_supported(resp, PID_SUPPORTED, &s_supported[0])) {
        if (contains(resp, "UNABLE") || contains(resp, "NO DATA") || contains(resp, "ERROR")) {
            io->status("Carro nao respondeu. Ignicao ligada?");
        } else {
            io->status("Resposta inesperada do ELM327");
        }
        return false;
    }
    s_supported_read[0] = true;

    /* Blocos seguintes (21..40, 41..60), se a ECU disser que existem (último bit do anterior) */
    for (int i = 1; i < SUPPORTED_BLOCKS; i++) {
        if (!(s_supported[i - 1] & 1) || !io->keep_running()) break;
        char cmd[8];
        snprintf(cmd, sizeof(cmd), "01%02X", i * 0x20);
        if (command(io, cmd, resp, TIMEOUT_PID_MS) < 0) break;
        if (!parse_supported(resp, (uint8_t)(i * 0x20), &s_supported[i])) break;
        s_supported_read[i] = true;
    }

    /* Protocolo escolhido pelo ELM (ex.: "A6" = automático, CAN 11 bits 500k): só para depuração */
    command(io, "ATDPN", resp, TIMEOUT_AT_MS);
    return true;
}

typedef struct {
    uint8_t pid;
    uint8_t every;      /* consultado a cada tantas rodadas (1 = toda rodada) */
    uint8_t no_data;    /* respostas NO DATA seguidas */
    bool    ever_ok;    /* já respondeu ao menos uma vez nesta sessão */
    bool    disabled;   /* carro não tem esse PID */
} pid_slot_t;

void elm327_session(const elm327_io_t *io)
{
    if (!init_adapter(io)) {
        io->sleep_ms(3000);   /* espera antes de tentar de novo */
        return;
    }

    pid_slot_t pids[] = {
        { .pid = PID_SPEED, .every = 1 },
        { .pid = PID_RPM, .every = 1 },
        { .pid = PID_MAP, .every = MID_EVERY },
        { .pid = PID_THROTTLE, .every = MID_EVERY },
        { .pid = PID_PEDAL, .every = MID_EVERY },
        { .pid = PID_MAF, .every = MID_EVERY },
        { .pid = PID_LOAD, .every = MID_EVERY },
        { .pid = PID_COOLANT, .every = SLOW_EVERY },
        { .pid = PID_OIL_TEMP, .every = SLOW_EVERY },
        { .pid = PID_INTAKE, .every = SLOW_EVERY },
        { .pid = PID_AMBIENT, .every = SLOW_EVERY },
        { .pid = PID_BARO, .every = SLOW_EVERY },
        { .pid = PID_O2_B1S1, .every = SLOW_EVERY },
        { .pid = PID_ADVANCE, .every = SLOW_EVERY },
        { .pid = PID_STATUS, .every = SLOW_EVERY },
    };
    const int npids = sizeof(pids) / sizeof(pids[0]);

    /* O que a ECU diz que não tem nem é perguntado */
    int enabled = 0, fast_enabled = 0;
    for (int i = 0; i < npids; i++) {
        pids[i].disabled = !pid_supported(pids[i].pid);
        if (!pids[i].disabled) {
            enabled++;
            if (pids[i].every == 1) fast_enabled++;
        }
    }
    if (enabled == 0) {
        io->status("Carro nao informa nenhum dado usado");
        io->sleep_ms(3000);
        return;
    }

    char resp[RESP_SIZE];
    int timeouts = 0;
    int empty_rounds = 0;
    uint32_t round = 0;
    io->status("ELM327: lendo dados do carro");

    while (io->keep_running()) {
        elm327_values_t v = {
            NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN,
            NAN, NAN, NAN, NAN, NAN, NAN, -1,
        };
        bool slow_round = (round % SLOW_EVERY) == 0;
        bool got_fast = false;

        for (int i = 0; i < npids && io->keep_running(); i++) {
            pid_slot_t *s = &pids[i];
            if (s->disabled || (round % s->every) != 0) continue;

            char cmd[8];
            snprintf(cmd, sizeof(cmd), "01%02X", s->pid);
            if (command(io, cmd, resp, TIMEOUT_PID_MS) < 0) {
                if (++timeouts >= MAX_TIMEOUTS_IN_ROW) {
                    io->status("ELM327 parou de responder");
                    return;
                }
                continue;
            }
            timeouts = 0;

            uint8_t b[4];
            int n = elm327_parse_pid(resp, s->pid, b, 4);
            if (n == 0) {
                /* Só desiste de um PID que nunca respondeu: um NO DATA passageiro (partida,
                 * ECU ocupada) não pode congelar a velocidade ou a rotação até o próximo boot */
                if (!s->ever_ok && contains(resp, "NO DATA") && ++s->no_data >= MAX_NO_DATA) {
                    s->disabled = true;
                    if (s->every == 1) fast_enabled--;
                }
                continue;
            }
            s->no_data = 0;
            s->ever_ok = true;
            if (s->every == 1) got_fast = true;

            switch (s->pid) {
            case PID_SPEED:    v.speed_kmh = b[0]; break;
            case PID_RPM:      if (n >= 2) v.rpm = (b[0] * 256 + b[1]) / 4.0f; break;
            case PID_COOLANT:  v.coolant_c = (float)b[0] - 40; break;
            case PID_OIL_TEMP: v.oil_c = (float)b[0] - 40; break;
            case PID_MAP:      v.map_kpa = b[0]; break;
            case PID_THROTTLE: v.throttle_pct = b[0] * 100.0f / 255.0f; break;
            case PID_PEDAL:    v.pedal_pct = b[0] * 100.0f / 255.0f; break;
            case PID_MAF:      if (n >= 2) v.maf_gs = (b[0] * 256 + b[1]) / 100.0f; break;
            case PID_LOAD:     v.load_pct = b[0] * 100.0f / 255.0f; break;
            case PID_INTAKE:   v.intake_c = (float)b[0] - 40; break;
            case PID_AMBIENT:  v.ambient_c = (float)b[0] - 40; break;
            case PID_BARO:     v.baro_kpa = b[0]; break;
            case PID_O2_B1S1:  v.o2_mv = b[0] * 5.0f; break;   /* A / 200 V */
            case PID_ADVANCE:  v.advance_deg = b[0] / 2.0f - 64; break;
            case PID_STATUS:   v.dtc_count = b[0] & 0x7F; break;
            }
        }

        /* Tensão da bateria medida pelo próprio ELM327 no pino 16 ("12.6V") */
        if (slow_round && io->keep_running() && command(io, "ATRV", resp, TIMEOUT_AT_MS) >= 0) {
            char *p = resp;
            while (*p && !isdigit((unsigned char)*p)) p++;
            char *end;
            float volts = strtof(p, &end);
            if (end != p && volts > 5 && volts < 20) v.battery_v = volts;
        }

        io->publish(&v);
        round++;

        /* Carro parou de responder (desligou / partida): recomeça do ATZ */
        if (fast_enabled > 0) {
            empty_rounds = got_fast ? 0 : empty_rounds + 1;
            if (empty_rounds >= MAX_EMPTY_ROUNDS) {
                io->status("Carro parou de responder, reiniciando...");
                io->sleep_ms(1000);
                return;
            }
        } else if (!slow_round) {
            io->sleep_ms(100);   /* só há PIDs lentos: não gira em falso entre as rodadas lentas */
        }
    }
}
