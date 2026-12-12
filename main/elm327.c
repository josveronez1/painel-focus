#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#include "elm327.h"

/* PIDs do modo 01 (SAE J1979) */
#define PID_SUPPORTED   0x00
#define PID_COOLANT     0x05   /* A - 40 °C */
#define PID_RPM         0x0C   /* (256A + B) / 4 */
#define PID_SPEED       0x0D   /* A km/h */
#define PID_OIL_TEMP    0x5C   /* A - 40 °C (muitos carros não informam) */

#define TIMEOUT_AT_MS        1500
#define TIMEOUT_RESET_MS     3000
#define TIMEOUT_SEARCH_MS   15000   /* a 1ª consulta faz o ELM procurar o protocolo do carro */
#define TIMEOUT_PID_MS       1500

#define MAX_TIMEOUTS_IN_ROW  5      /* tantas consultas sem resposta = ELM327 travou */
#define MAX_NO_DATA          3      /* tantas respostas "NO DATA" = carro não tem esse PID */
#define SLOW_EVERY           10     /* temperaturas e tensão: 1 a cada 10 rodadas */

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
    uint8_t b[4];
    if (elm327_parse_pid(resp, PID_SUPPORTED, b, 4) == 0) {
        if (contains(resp, "UNABLE") || contains(resp, "NO DATA") || contains(resp, "ERROR")) {
            io->status("Carro nao respondeu. Ignicao ligada?");
        } else {
            io->status("Resposta inesperada do ELM327");
        }
        return false;
    }
    return true;
}

typedef struct {
    uint8_t pid;
    bool    slow;       /* consultado só a cada SLOW_EVERY rodadas */
    uint8_t no_data;    /* respostas NO DATA seguidas */
    bool    disabled;   /* carro não tem esse PID */
} pid_slot_t;

void elm327_session(const elm327_io_t *io)
{
    if (!init_adapter(io)) {
        io->sleep_ms(3000);   /* espera antes de tentar de novo */
        return;
    }

    pid_slot_t pids[] = {
        { PID_SPEED,    false, 0, false },
        { PID_RPM,      false, 0, false },
        { PID_COOLANT,  true,  0, false },
        { PID_OIL_TEMP, true,  0, false },
    };
    const int npids = sizeof(pids) / sizeof(pids[0]);

    char resp[RESP_SIZE];
    int timeouts = 0;
    uint32_t round = 0;
    io->status("ELM327: lendo dados do carro");

    while (io->keep_running()) {
        elm327_values_t v = { NAN, NAN, NAN, NAN, NAN };
        bool slow_round = (round % SLOW_EVERY) == 0;

        for (int i = 0; i < npids && io->keep_running(); i++) {
            pid_slot_t *s = &pids[i];
            if (s->disabled || (s->slow && !slow_round)) continue;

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
                if (contains(resp, "NO DATA") && ++s->no_data >= MAX_NO_DATA) s->disabled = true;
                continue;
            }
            s->no_data = 0;

            switch (s->pid) {
            case PID_SPEED:    v.speed_kmh = b[0]; break;
            case PID_RPM:      if (n >= 2) v.rpm = (b[0] * 256 + b[1]) / 4.0f; break;
            case PID_COOLANT:  v.coolant_c = (float)b[0] - 40; break;
            case PID_OIL_TEMP: v.oil_c = (float)b[0] - 40; break;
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
    }
}
