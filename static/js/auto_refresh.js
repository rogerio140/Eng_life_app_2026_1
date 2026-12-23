/*
 * EngLife - Atualização Automática em Tempo Real (sem travar formulários)
 * Faz polling leve em /api/status-geral a cada 5s e atualiza badges, horários e contadores.
 */
(function () {
    const INTERVALO_MS = 5000;
    let ativo = true;
    let emAndamento = false;
    let totalEquipamentosAnterior = null;

    function temFormularioAtivo() {
        const tag = document.activeElement ? document.activeElement.tagName : '';
        if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return true;
        // Não recarrega páginas de configuração/cadastro/relatórios com gráficos
        const path = window.location.pathname || '';
        if (
            path.includes('/configuracoes/') ||
            path.includes('/cadastrar') ||
            path.includes('/editar') ||
            path.includes('/relatorios')
        ) {
            return true;
        }
        return false;
    }

    function injetarEstilos() {
        if (document.getElementById('englife-live-styles')) return;
        const style = document.createElement('style');
        style.id = 'englife-live-styles';
        style.textContent = `
            @keyframes englifePulse {
                0% { box-shadow: 0 0 0 0 rgba(40, 167, 69, 0.55); }
                70% { box-shadow: 0 0 0 7px rgba(40, 167, 69, 0); }
                100% { box-shadow: 0 0 0 0 rgba(40, 167, 69, 0); }
            }
            .englife-live-pill {
                position: fixed;
                right: 18px;
                bottom: 18px;
                z-index: 1050;
                background: rgba(255, 255, 255, 0.96);
                border: 1px solid rgba(46, 139, 87, 0.28);
                border-radius: 999px;
                padding: 6px 12px;
                box-shadow: 0 4px 16px rgba(0, 0, 0, 0.12);
                display: inline-flex;
                align-items: center;
                gap: 8px;
                font-size: 0.78rem;
                color: #34495e;
                user-select: none;
            }
            .englife-live-dot {
                width: 9px;
                height: 9px;
                border-radius: 50%;
                background: #28a745;
                animation: englifePulse 2s infinite;
                flex-shrink: 0;
            }
            .englife-live-dot.paused {
                background: #6c757d;
                animation: none;
            }
            .englife-live-dot.error {
                background: #dc3545;
                animation: none;
            }
            .englife-live-btn {
                border: none;
                background: transparent;
                color: #2E8B57;
                cursor: pointer;
                padding: 0 3px;
                font-size: 0.82rem;
                line-height: 1;
            }
            .englife-live-btn:hover {
                color: #1e6b4a;
            }
        `;
        document.head.appendChild(style);
    }

    function criarIndicador() {
        if (document.getElementById('englife-live-pill')) return;
        injetarEstilos();
        const pill = document.createElement('div');
        pill.id = 'englife-live-pill';
        pill.className = 'englife-live-pill';
        pill.innerHTML = `
            <span id="englife-live-dot" class="englife-live-dot"></span>
            <span id="englife-live-text">Ao vivo</span>
            <button type="button" id="englife-live-refresh" class="englife-live-btn" title="Atualizar agora">
                <i class="fas fa-sync-alt"></i>
            </button>
            <button type="button" id="englife-live-toggle" class="englife-live-btn" title="Pausar/Retomar atualização automática">
                <i class="fas fa-pause"></i>
            </button>
        `;
        document.body.appendChild(pill);

        document.getElementById('englife-live-refresh').addEventListener('click', () => {
            atualizarStatusAgora(true);
        });

        document.getElementById('englife-live-toggle').addEventListener('click', () => {
            ativo = !ativo;
            const dot = document.getElementById('englife-live-dot');
            const text = document.getElementById('englife-live-text');
            const icon = document.querySelector('#englife-live-toggle i');
            if (ativo) {
                dot.classList.remove('paused', 'error');
                icon.className = 'fas fa-pause';
                text.textContent = 'Ao vivo';
                atualizarStatusAgora(true);
            } else {
                dot.classList.add('paused');
                icon.className = 'fas fa-play';
                text.textContent = 'Pausado';
            }
        });
    }

    function aplicarBadgeStatus(el, online) {
        const estilo = el.dataset.liveStyle || 'status-badge';
        if (estilo === 'status-badge') {
            el.className = 'status-badge ' + (online ? 'status-online' : 'status-offline');
            el.innerHTML = '<i class="fas fa-circle me-1"></i>' + (online ? 'Online' : 'Offline');
        } else if (estilo === 'badge-pill') {
            el.className = online ? 'badge-online' : 'badge-offline';
            el.innerHTML = '<i class="fas fa-circle" style="font-size: 8px;"></i> ' + (online ? 'Online' : 'Offline');
        } else if (estilo === 'bootstrap-badge') {
            el.className = 'badge ' + (online ? 'bg-success' : 'bg-secondary');
            el.innerHTML = '<i class="fas fa-circle me-1"></i> ' + (online ? 'Online' : 'Offline');
        } else if (estilo === 'ver-equipamento') {
            el.className = 'badge ' + (online ? 'bg-success' : 'bg-secondary') + ' fs-6';
            el.innerHTML = `<span class="status-indicator ${online ? 'status-online' : 'status-offline'}"></span> ${online ? 'Online' : 'Offline'}`;
        } else if (estilo === 'info-card-text') {
            // Card colorido (fundo verde com texto branco): usa contraste claro
            el.innerHTML = `<i class="fas fa-circle me-1" style="font-size: 10px; color: ${online ? '#b7ffca' : '#ffd1d1'};"></i> ${online ? 'Online' : 'Offline'}`;
        } else if (estilo === 'datalogger-badge') {
            el.className = 'datalogger-badge ' + (online ? 'badge-online' : 'badge-offline');
            el.innerHTML = '<i class="fas fa-circle me-1"></i>' + (online ? 'Online' : 'Offline');
        }
    }

    async function atualizarStatusAgora(animarBotao = false) {
        if (emAndamento) return;
        emAndamento = true;

        const dot = document.getElementById('englife-live-dot');
        const text = document.getElementById('englife-live-text');
        const syncIcon = document.querySelector('#englife-live-refresh i');
        if (animarBotao && syncIcon) syncIcon.classList.add('fa-spin');

        try {
            const resp = await fetch('/api/status-geral?t=' + Date.now(), {
                credentials: 'same-origin',
                cache: 'no-store',
                headers: { 'Accept': 'application/json' }
            });

            const contentType = resp.headers.get('content-type') || '';
            if (resp.status === 401 || resp.redirected || !contentType.includes('application/json')) {
                ativo = false;
                if (dot) dot.classList.add('paused');
                if (text) text.textContent = 'Sessão expirada';
                return;
            }
            if (!resp.ok) throw new Error('HTTP ' + resp.status);

            const data = await resp.json();
            if (data.status !== 'sucesso') return;

            // Se surgiu ou foi removido um equipamento em página de listagem sem formulário, recarrega suavemente
            if (data.resumo && typeof data.resumo.total_equipamentos === 'number') {
                if (
                    totalEquipamentosAnterior !== null &&
                    data.resumo.total_equipamentos !== totalEquipamentosAnterior &&
                    !temFormularioAtivo()
                ) {
                    window.location.reload();
                    return;
                }
                totalEquipamentosAnterior = data.resumo.total_equipamentos;
            }

            const mapa = new Map();
            (data.equipamentos || []).forEach(eq => mapa.set(String(eq.id), eq));

            // 1. Atualiza badges de status de equipamentos
            document.querySelectorAll('[data-live-status]').forEach(el => {
                const eq = mapa.get(String(el.dataset.liveStatus));
                if (eq) aplicarBadgeStatus(el, !!eq.online);
            });

            // 2. Atualiza cards com classe online/offline (ex: relatórios)
            document.querySelectorAll('[data-live-card]').forEach(el => {
                const eq = mapa.get(String(el.dataset.liveCard));
                if (eq) {
                    el.classList.toggle('online', !!eq.online);
                    el.classList.toggle('offline', !eq.online);
                }
            });

            // 3. Atualiza textos de última comunicação
            document.querySelectorAll('[data-live-lastcomm]').forEach(el => {
                const eq = mapa.get(String(el.dataset.liveLastcomm));
                if (eq && eq.ultima_comunicacao) {
                    el.textContent = eq.ultima_comunicacao;
                }
            });

            // 4. Atualiza contadores do dashboard
            if (data.resumo) {
                document.querySelectorAll('[data-live-stat="equipamentos_online"]').forEach(el => {
                    el.textContent = data.resumo.equipamentos_online;
                });
                document.querySelectorAll('[data-live-stat="total_equipamentos"]').forEach(el => {
                    el.textContent = data.resumo.total_equipamentos;
                });
                document.querySelectorAll('[data-live-stat="porcentagem_online"]').forEach(el => {
                    el.textContent = data.resumo.porcentagem_online + '% ativos';
                });
                document.querySelectorAll('[data-live-stat="online_resumo"]').forEach(el => {
                    el.textContent = `${data.resumo.equipamentos_online} (${data.resumo.porcentagem_online}%)`;
                });
            }

            if (dot && ativo) dot.classList.remove('error', 'paused');
            if (text && ativo) text.textContent = 'Ao vivo • ' + data.timestamp;
        } catch (err) {
            if (dot) dot.classList.add('error');
            if (text) text.textContent = 'Reconectando...';
        } finally {
            emAndamento = false;
            if (syncIcon) {
                setTimeout(() => syncIcon.classList.remove('fa-spin'), 350);
            }
        }
    }

    document.addEventListener('DOMContentLoaded', () => {
        criarIndicador();
        atualizarStatusAgora(false);

        setInterval(() => {
            if (ativo && !document.hidden) {
                atualizarStatusAgora(false);
            }
        }, INTERVALO_MS);

        document.addEventListener('visibilitychange', () => {
            if (!document.hidden && ativo) {
                atualizarStatusAgora(false);
            }
        });
    });
})();
