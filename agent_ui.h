#ifndef FOLIO_AGENT_UI_H
#define FOLIO_AGENT_UI_H
#include <cui/cui.h>
#include <stdbool.h>
#include "agent.h"

/* Right-hand agent panel: header, transcript, approval card, composer. */
void agent_ui_panel(cui_ctx *ui, Agent *agent, bool *open, bool *settings_open);
/* Provider / model / key dialog. */
void agent_ui_settings(cui_ctx *ui, Agent *agent, bool *open);

#endif
