// 真實走過 HCD 的 SETUP、可選 DATA 和 STATUS，再由任務取回完成的 URB。
static hcd_pipe_event_t irq_step(hcd_pipe_handle_t handle)
{
    pipe_t *p = (pipe_t *)handle;
    usb_dwc_hal_chan_t *c = p->chan_obj;
    assert(!p->cs_flags.s3_parked && c->chan_ctx == p && bound(c));
    assert(c->regs->addr == p->ep_char.dev_addr && c->regs->mps == p->ep_char.mps && c->regs->ls == p->ep_char.ls_via_fs_hub);
    bool yield = false;
    HCD_ENTER_CRITICAL();
    hcd_pipe_event_t event = _intr_hdlr_chan(p, c, &yield);
    HCD_EXIT_CRITICAL();
    return event;
}

static void complete_ctrl(hcd_pipe_handle_t h, bool data)
{
    assert(irq_step(h) == HCD_PIPE_EVENT_NONE);
    if (data) assert(irq_step(h) == HCD_PIPE_EVENT_NONE);
    assert(irq_step(h) == HCD_PIPE_EVENT_URB_DONE);
}

static void ctrl_transfer(hcd_pipe_handle_t h, bool data)
{
    uint8_t bytes[16] = {data ? 0x80 : 0, data ? 6 : 9, 0,0,0,0, data ? 8 : 0};
    urb_t u = {.transfer = {.data_buffer = bytes, .data_buffer_size = sizeof bytes, .num_bytes = data ? 16 : 8}};
    assert(hcd_urb_enqueue(h, &u) == ESP_OK);
    complete_ctrl(h, data);
    assert(hcd_urb_dequeue(h) == &u && u.transfer.status == USB_TRANSFER_STATUS_COMPLETED);
    assert(u.transfer.actual_num_bytes == u.transfer.num_bytes && !hcd_urb_dequeue(h));
}

static void configure_ctrl(hcd_pipe_handle_t h, uint8_t addr)
{
    ctrl_transfer(h, true);
    assert(hcd_pipe_update_mps(h, 8) == ESP_OK);
    ctrl_transfer(h, false);
    assert(hcd_pipe_update_dev_addr(h, addr) == ESP_OK);
    ctrl_transfer(h, true);
    ctrl_transfer(h, false);
}

static bool ctrl_flushed(hcd_pipe_handle_t h, hcd_pipe_event_t e, void *arg, bool isr)
{
    assert(h && e == HCD_PIPE_EVENT_URB_DONE && !isr && !hcd_lock);
    (*(int *)arg)++;
    return false;
}

// 同時讓五個控制端點排隊，另有一個已在輪詢的鍵鼠端點。每一階段都要保留
// 原裝置的地址、最大封包、低速旗標和中斷 IN 的實體位置，結束後不能漏掉任何 URB。
static void test_ctrl(void)
{
    uint8_t in[16] = {0x80,6,0,0,0,0,8}, out[16] = {0,1,0,0,0,0,8}, no_data[8] = {0,9}, keys[8] = {0};
#define REQUEST(buf) {.transfer = {.data_buffer = buf, .data_buffer_size = sizeof buf, .num_bytes = sizeof buf}}
    int callbacks = 0;
    hcd_pipe_config_t cfg = ep0;
    cfg.callback = ctrl_flushed;
    cfg.callback_arg = &callbacks;
    hcd_pipe_config_t interrupt = ep1;
    interrupt.callback = ctrl_flushed;
    interrupt.callback_arg = &callbacks;
    unsigned count = 0;
    for (unsigned fixed = 4; fixed <= 7; fixed++) for (int reverse = 0; reverse < 2; reverse++)
    for (int rotate = 0; rotate < 5; rotate++) for (int mode = 0; mode < 6; mode++) {
        init_host();
        hcd_pipe_handle_t intr = NULL, h[5] = {0}, next = NULL;
        assert(alloc_pipe(&interrupt, &intr) == ESP_OK);
        for (unsigned i = 1; i < fixed; i++) occupy(&ep1);
        if (fixed == 7) assert(alloc_pipe(&ep1, &next) == ESP_ERR_NOT_SUPPORTED);
        urb_t poll = REQUEST(keys), req[5] = {REQUEST(in), REQUEST(out), REQUEST(no_data), REQUEST(in), REQUEST(out)};
        urb_t extra = REQUEST(no_data), another = REQUEST(in), late = REQUEST(out);
        assert(hcd_urb_enqueue(intr, &poll) == ESP_OK);
        unsigned channel = ((pipe_t *)intr)->chan_obj->flags.chan_idx;
        for (int i = 0; i < 5; i++) {
            cfg.dev_speed = i % 2 ? USB_SPEED_LOW : USB_SPEED_FULL;
            assert(hcd_pipe_alloc((hcd_port_handle_t)&root, &cfg, &h[i]) == ESP_OK);
            configure_ctrl(h[i], i + 1);
            assert(hcd_pipe_update_mps(h[i], i % 2 ? 8 : 64) == ESP_OK);
        }
        int order[5];
        for (int i = 0; i < 5; i++) {
            int k = order[i] = (rotate + (reverse ? 5 - i : i)) % 5;
            assert(hcd_urb_enqueue(h[k], &req[k]) == ESP_OK);
            assert(hcd_pipe_free(h[k]) == ESP_ERR_INVALID_STATE);
            assert(hcd_pipe_update_dev_addr(h[k], 99) == ESP_ERR_INVALID_STATE);
            assert(hcd_pipe_update_mps(h[k], 32) == ESP_ERR_INVALID_STATE);
        }
        s3_channel_load_t load = s3_channel_load();
        assert(load.used == 8 && load.fixed == fixed && load.busy == 8 - fixed && load.waiting == fixed - 3);
        assert(load.parked == load.waiting);
        // 第八條是控制傳輸而不是永久被佔用。新裝置仍可建立 EP0，先等前一筆收完。
        cfg.dev_speed = USB_SPEED_LOW;
        assert(alloc_pipe(&cfg, &next) == ESP_OK);
        assert(hcd_urb_enqueue(next, &late) == ESP_OK && late.hcd_var == URB_HCD_STATE_PENDING);
        const int first = order[0], last = order[4];
        assert(hcd_urb_enqueue(h[last], &extra) == ESP_OK);
        assert(hcd_urb_enqueue(h[last], &another) == ESP_OK);
        assert(hcd_urb_enqueue(h[last], &extra) == ESP_ERR_INVALID_STATE);
        switch (mode) {
        case 0: // 第一筆尚未送出就取消，接續同一個端點的其他請求
            assert(hcd_urb_abort(&req[last]) == ESP_OK && hcd_urb_dequeue(h[last]) == &req[last]);
            assert(req[last].transfer.status == USB_TRANSFER_STATUS_CANCELED);
            break;
        case 1: // 等待時暫停後恢復
            assert(hcd_pipe_command(h[last], HCD_PIPE_CMD_HALT) == ESP_OK);
            assert(hcd_pipe_command(h[last], HCD_PIPE_CMD_CLEAR) == ESP_OK);
            break;
        case 2: // 尚未有實體通道就拔掉其中一個裝置
            callbacks = 0;
            assert(hcd_pipe_command(h[last], HCD_PIPE_CMD_HALT) == ESP_OK);
            assert(hcd_pipe_command(h[last], HCD_PIPE_CMD_FLUSH) == ESP_OK && callbacks == 1);
            assert(hcd_urb_dequeue(h[last]) == &req[last] && hcd_urb_dequeue(h[last]) == &extra);
            assert(hcd_urb_dequeue(h[last]) == &another && another.transfer.status == USB_TRANSFER_STATUS_CANCELED);
            assert(hcd_pipe_free(h[last]) == ESP_OK);
            h[last] = NULL;
            break;
        case 3: // 控制傳輸途中 HALT
            assert(irq_step(h[first]) == HCD_PIPE_EVENT_NONE);
            assert(hcd_pipe_command(h[first], HCD_PIPE_CMD_HALT) == ESP_OK);
            assert(hcd_urb_dequeue(h[first]) == &req[first] && req[first].transfer.status == USB_TRANSFER_STATUS_CANCELED);
            assert(hcd_pipe_command(h[first], HCD_PIPE_CMD_CLEAR) == ESP_OK);
            break;
        case 4: // 裝置回 STALL，清除後必須能再用
            ((pipe_t *)h[first])->chan_obj->event = USB_DWC_HAL_CHAN_EVENT_ERROR;
            assert(irq_step(h[first]) == HCD_PIPE_EVENT_ERROR_STALL);
            assert(hcd_urb_dequeue(h[first]) == &req[first] && req[first].transfer.status == USB_TRANSFER_STATUS_STALL);
            assert(hcd_pipe_command(h[first], HCD_PIPE_CMD_CLEAR) == ESP_OK);
            break;
        case 5: // 整座 Hub 斷線。不能啟動原本還在等的請求
            root.flags.conn_dev_ena = 0;
            root.state = HCD_PORT_STATE_RECOVERY;
            for (int i = 0; i < 7; i++) {
                hcd_pipe_handle_t d = i < 5 ? h[order[i]] : i == 5 ? next : intr;
                assert(hcd_pipe_command(d, HCD_PIPE_CMD_HALT) == ESP_OK);
                assert(hcd_pipe_command(d, HCD_PIPE_CMD_FLUSH) == ESP_OK);
                urb_t *u;
                int n = 0;
                while ((u = hcd_urb_dequeue(d))) {
                    assert(u->transfer.status == USB_TRANSFER_STATUS_NO_DEVICE);
                    n++;
                }
                assert(n == (i == 4 ? 3 : 1));
                assert(hcd_pipe_command(d, HCD_PIPE_CMD_CLEAR) == ESP_ERR_INVALID_STATE);
                assert(hcd_pipe_free(d) == ESP_OK);
                if (i < 5) assert(late.hcd_var == URB_HCD_STATE_PENDING);
            }
            free_host();
            count++;
            continue;
        }
        for (int i = 0; i < 5; i++) {
            int k = order[i];
            if (!h[k]) continue;
            if (req[k].hcd_ptr) {
                complete_ctrl(h[k], k != 2);
                assert(hcd_urb_dequeue(h[k]) == &req[k] && req[k].transfer.status == USB_TRANSFER_STATUS_COMPLETED);
            }
            if (k == last) {
                complete_ctrl(h[k], false);
                assert(hcd_urb_dequeue(h[k]) == &extra);
                complete_ctrl(h[k], true);
                assert(hcd_urb_dequeue(h[k]) == &another);
            }
            assert(!hcd_urb_dequeue(h[k]));
            assert(((pipe_t *)intr)->chan_obj->flags.chan_idx == channel && owners[channel]->flags.active);
        }
        complete_ctrl(next, true);
        assert(hcd_urb_dequeue(next) == &late && hcd_pipe_free(next) == ESP_OK);
        load = s3_channel_load();
        assert(load.used == fixed && !load.busy && !load.waiting && load.parked == 5u - (mode == 2));
        ctrl_transfer(h[first], true);
        assert(irq_step(intr) == HCD_PIPE_EVENT_URB_DONE && hcd_urb_dequeue(intr) == &poll);
        assert(poll.transfer.status == USB_TRANSFER_STATUS_COMPLETED && poll.transfer.actual_num_bytes == 8);
        free_host();
        count++;
    }
    printf("S3-A HCD 控制傳輸通過 %u 組（跨端點、排隊、取消、暫停、STALL、整座拔出）\n", count);
#undef REQUEST
}

static uint32_t poll_slots(hcd_pipe_handle_t handle)
{
    uint32_t slots = 0;
    unsigned c = ((pipe_t *)handle)->chan_obj->flags.chan_idx;
    for (unsigned i = 0; i < 32; i++) if (frames[i] & (1u << c)) slots |= 1u << i;
    return slots;
}

// 使用 HAL 實際填入的 32 幀表，先插兩件再交換其中一件，留下的端點持續輪詢。
static void test_ls(void)
{
    const uint8_t intervals[] = {10, 12, 16, 20, 24, 32, 40, 255};
    unsigned cold = 0, replug = 0, count = 0;
    for (unsigned hubs = 1; hubs <= 2; hubs++)
    for (unsigned first = 0; first <= 1; first++)
    for (unsigned stay = 0; stay <= 1; stay++)
    for (size_t i = 0; i < sizeof intervals; i++) for (size_t j = 0; j < sizeof intervals; j++) {
        init_host();
        hcd_pipe_handle_t ctl[2] = {0}, in[2] = {0};
        hcd_pipe_config_t hub = ep1;
        hub.dev_speed = USB_SPEED_FULL;
        for (unsigned n = 0; n < hubs; n++) {
            hcd_pipe_handle_t c = NULL;
            hcd_pipe_config_t cfg = ep0;
            cfg.dev_speed = USB_SPEED_FULL;
            assert(hcd_pipe_alloc((hcd_port_handle_t)&root, &cfg, &c) == ESP_OK);
            configure_ctrl(c, n + 1);
            hub.dev_addr = n + 1;
            occupy(&hub);
        }
        usb_ep_desc_t d[2] = {desc, desc};
        d[0].bInterval = intervals[i];
        d[1].bInterval = intervals[j];
        hcd_pipe_config_t cfg[2] = {ep1, ep1};
        for (int m = 0; m < 2; m++) {
            cfg[m].dev_addr = m + 3;
            cfg[m].ep_desc = &d[m];
            assert(alloc_pipe(&ep0, &ctl[m]) == ESP_OK);
            configure_ctrl(ctl[m], m + 3);
        }
        assert(alloc_pipe(&cfg[first], &in[first]) == ESP_OK);
        assert(alloc_pipe(&cfg[!first], &in[!first]) == ESP_OK);
        uint32_t old = poll_slots(in[stay]);
        assert(old && poll_slots(in[!stay]));
        const uint32_t moved = poll_slots(in[!stay]);
        cold += !!(old & moved);
        uint8_t bytes[8] = {0};
        urb_t u = {.transfer = {.data_buffer = bytes, .data_buffer_size = 8, .num_bytes = 8}};
        assert(hcd_urb_enqueue(in[stay], &u) == ESP_OK);
        assert(hcd_pipe_free(in[!stay]) == ESP_OK && hcd_pipe_free(ctl[!stay]) == ESP_OK);
        ctl[!stay] = in[!stay] = NULL;
        assert(alloc_pipe(&ep0, &ctl[!stay]) == ESP_OK);
        configure_ctrl(ctl[!stay], cfg[!stay].dev_addr);
        assert(alloc_pipe(&cfg[!stay], &in[!stay]) == ESP_OK);
        assert(poll_slots(in[stay]) == old && poll_slots(in[!stay]));
        assert(__builtin_popcount(moved) == __builtin_popcount(poll_slots(in[!stay])));
        replug += !!(old & poll_slots(in[!stay]));
        assert(irq_step(in[stay]) == HCD_PIPE_EVENT_URB_DONE && hcd_urb_dequeue(in[stay]) == &u);
        free_host();
        count++;
    }
    assert(!cold && !replug);
    printf("S3-A 低速雙輸入 %u 組，同時上電 %u 組同幀、換插 %u 組同幀\n", count, cold, replug);
}

// 全速裝置不需要 PRE。沒有空相位時仍維持 IDF 的間隔，不靠降速消除衝突。
static void test_phase_edges(void)
{
    for (int full = 0; full < 2; full++) for (int crowded = 0; crowded < 2; crowded++) {
        init_host();
        hcd_pipe_config_t fs = ep1;
        fs.dev_speed = USB_SPEED_FULL;
        occupy(&fs);
        usb_ep_desc_t d = desc;
        d.bInterval = crowded ? 1 : 2;
        hcd_pipe_config_t low = ep1;
        low.ep_desc = &d;
        hcd_pipe_handle_t a = NULL, b = NULL;
        assert(alloc_pipe(&low, &a) == ESP_OK);
        occupy(&fs);
        low.dev_addr = 3;
        if (full) low.dev_speed = USB_SPEED_FULL;
        assert(alloc_pipe(&low, &b) == ESP_OK);
        assert(!!(poll_slots(a) & poll_slots(b)) == (full || crowded));
        assert(__builtin_popcount(poll_slots(b)) == (crowded ? 32 : 16));
        free_host();
    }
}

// 常駐端點釋放時即喚醒等待的 EP0，不必等另一筆控制傳輸先被收回。
static void test_free_wakes(void)
{
    init_host();
    hcd_pipe_handle_t a = NULL, b = NULL, removed = NULL;
    assert(alloc_pipe(&ep1, &removed) == ESP_OK);
    for (unsigned i = 0; i < 6; i++) occupy(&ep1);
    assert(alloc_pipe(&ep0, &a) == ESP_OK && alloc_pipe(&ep0, &b) == ESP_OK);
    uint8_t x[8] = {0}, y[8] = {0};
    urb_t u = {.transfer = {.data_buffer = x, .data_buffer_size = 8, .num_bytes = 8}};
    urb_t v = {.transfer = {.data_buffer = y, .data_buffer_size = 8, .num_bytes = 8}};
    assert(hcd_urb_enqueue(a, &u) == ESP_OK && hcd_urb_enqueue(b, &v) == ESP_OK);
    assert(s3_channel_load().waiting == 1);
    assert(hcd_pipe_free(removed) == ESP_OK && s3_channel_load().waiting == 0);
    assert(s3_channels() == 8);
    complete_ctrl(b, false);
    assert(hcd_urb_dequeue(b) == &v);
    complete_ctrl(a, false);
    assert(hcd_urb_dequeue(a) == &u);
    free_host();
}
