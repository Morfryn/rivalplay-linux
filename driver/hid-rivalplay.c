// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * HID driver for the RivalPlay wired controller in Android mode (0079:181c,
 * "SHANWAN Android Gamepad").
 *
 * The report descriptor declares an 11 byte input report, but the pad only
 * sends 10 bytes: the final constant byte is missing. The HID core drops
 * reports shorter than declared, so without a fixup no input arrives.
 *
 * The pad is then exposed with the same layout, name and ID that xpad gives
 * it in X-Input mode, so that games see the same controller in both modes.
 * The guide button (H) is reported by the second interface as the consumer
 * usage "AC Home": it is forwarded to the gamepad as BTN_MODE.
 *
 * Holding H switches the pad from X-Input to Android mode, but not back. A USB
 * suspend does bring it back, so a long press is announced with a uevent and
 * user space (rivalplay-xinput) suspends the pad for a moment.
 */

#include <linux/hid.h>
#include <linux/input.h>
#include <linux/jiffies.h>
#include <linux/kobject.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/version.h>
#include <linux/workqueue.h>

#define PAD_RDESC_SIZE		97
#define KEYS_RDESC_SIZE		114

#define KEYS_REPORT_ID		2
#define KEYS_HOME_BYTE		2
#define KEYS_HOME_BIT		BIT(3)

#define LONG_PRESS_MS		3000
/* H may still be held from the switch to Android mode: ignore it at first */
#define SETTLE_MS		2000

struct rivalplay {
	struct list_head node;
	struct device *usb;		/* USB device shared by both interfaces */
	struct input_dev *input;	/* gamepad, NULL until configured */
	bool is_pad;

	/* Only used by the interface that reports H */
	struct hid_device *hdev;
	struct delayed_work long_press;
	unsigned long ready;		/* jiffies after which H counts */
	bool home;
};

/* Pads currently bound; protects the use of ->input by the other interface. */
static LIST_HEAD(rivalplay_pads);
static DEFINE_SPINLOCK(rivalplay_lock);

/* Report Size (8), Report Count (1), Input (Const), End Collection */
static const __u8 rivalplay_tail[] = {
	0x75, 0x08, 0x95, 0x01, 0x81, 0x01, 0xc0
};

/* Indexed by HID button number; 0 means the pad has no such button. */
static const u16 rivalplay_buttons[] = {
	[1] = BTN_A,		[2] = BTN_B,
	[4] = BTN_X,		[5] = BTN_Y,
	[7] = BTN_TL,		[8] = BTN_TR,
	[11] = BTN_SELECT,	[12] = BTN_START,
	[13] = BTN_MODE,
	[14] = BTN_THUMBL,	[15] = BTN_THUMBR,
};

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0)
#define rdesc_ret __u8
#else
#define rdesc_ret const __u8
#endif

static rdesc_ret *rivalplay_report_fixup(struct hid_device *hdev, __u8 *rdesc,
					 unsigned int *rsize)
{
	struct rivalplay *rp = hid_get_drvdata(hdev);

	/* Other pads share this ID: only touch the exact broken descriptor. */
	if (rp && *rsize == PAD_RDESC_SIZE &&
	    !memcmp(rdesc + *rsize - sizeof(rivalplay_tail), rivalplay_tail,
		    sizeof(rivalplay_tail))) {
		hid_info(hdev, "fixing up report descriptor length\n");
		*rsize -= sizeof(rivalplay_tail) - 1;
		rdesc[*rsize - 1] = 0xc0;
		rp->is_pad = true;
	}
	return rdesc;
}

static int rivalplay_input_mapping(struct hid_device *hdev,
				   struct hid_input *hi, struct hid_field *field,
				   struct hid_usage *usage,
				   unsigned long **bit, int *max)
{
	struct rivalplay *rp = hid_get_drvdata(hdev);
	unsigned int id = usage->hid & HID_USAGE;
	u16 axis;

	if (!rp->is_pad)
		return 0;

	if ((usage->hid & HID_USAGE_PAGE) == HID_UP_BUTTON) {
		/* The digital copies of the triggers are dropped, as in xpad */
		if (id >= ARRAY_SIZE(rivalplay_buttons) || !rivalplay_buttons[id])
			return -1;
		hid_map_usage_clear(hi, usage, bit, max, EV_KEY,
				    rivalplay_buttons[id]);
		return 1;
	}

	switch (usage->hid) {
	case HID_GD_Z:
		axis = ABS_RX;
		break;
	case HID_GD_RZ:
		axis = ABS_RY;
		break;
	case HID_UP_SIMULATION | 0xc4:	/* accelerator: right trigger */
		axis = ABS_RZ;
		break;
	case HID_UP_SIMULATION | 0xc5:	/* brake: left trigger */
		axis = ABS_Z;
		break;
	default:
		return 0;
	}
	hid_map_usage_clear(hi, usage, bit, max, EV_ABS, axis);
	return 1;
}

static int rivalplay_input_configured(struct hid_device *hdev,
				      struct hid_input *hi)
{
	struct rivalplay *rp = hid_get_drvdata(hdev);
	struct input_dev *input = hi->input;

	if (!rp->is_pad)
		return 0;

	input->name = "Generic X-Box pad";
	input->id.vendor = 0x331a;
	input->id.product = 0x502b;
	input_set_abs_params(input, ABS_Z, 0, 255, 0, 0);
	input_set_abs_params(input, ABS_RZ, 0, 255, 0, 0);
	rp->input = input;
	return 0;
}

static void rivalplay_long_press(struct work_struct *work)
{
	struct rivalplay *rp = container_of(work, struct rivalplay,
					    long_press.work);
	char *envp[] = { "RIVALPLAY_SWITCH=1", NULL };

	hid_info(rp->hdev, "long press on H: asking for X-Input mode\n");
	kobject_uevent_env(&rp->hdev->dev.kobj, KOBJ_CHANGE, envp);
}

static int rivalplay_raw_event(struct hid_device *hdev,
			       struct hid_report *report, u8 *data, int size)
{
	struct rivalplay *rp = hid_get_drvdata(hdev);
	struct rivalplay *pad;
	unsigned long flags;
	bool home;

	if (rp->is_pad || report->id != KEYS_REPORT_ID || size <= KEYS_HOME_BYTE)
		return 0;

	home = data[KEYS_HOME_BYTE] & KEYS_HOME_BIT;
	if (home && !rp->home && time_after(jiffies, rp->ready))
		schedule_delayed_work(&rp->long_press,
				      msecs_to_jiffies(LONG_PRESS_MS));
	else if (!home)
		cancel_delayed_work(&rp->long_press);
	rp->home = home;

	spin_lock_irqsave(&rivalplay_lock, flags);
	list_for_each_entry(pad, &rivalplay_pads, node) {
		if (pad->usb != rp->usb)
			continue;
		input_report_key(pad->input, BTN_MODE, home);
		input_sync(pad->input);
		break;
	}
	spin_unlock_irqrestore(&rivalplay_lock, flags);
	return 0;
}

static int rivalplay_probe(struct hid_device *hdev,
			   const struct hid_device_id *id)
{
	struct rivalplay *rp;
	unsigned long flags;
	bool is_keys;
	int ret;

	if (!hid_is_usb(hdev))
		return -EINVAL;

	rp = devm_kzalloc(&hdev->dev, sizeof(*rp), GFP_KERNEL);
	if (!rp)
		return -ENOMEM;
	INIT_LIST_HEAD(&rp->node);
	INIT_DELAYED_WORK(&rp->long_press, rivalplay_long_press);
	rp->hdev = hdev;
	rp->ready = jiffies + msecs_to_jiffies(SETTLE_MS);
	rp->usb = hdev->dev.parent->parent;	/* HID -> interface -> device */
	hid_set_drvdata(hdev, rp);

	ret = hid_parse(hdev);
	if (ret)
		return ret;

	/* The second interface only feeds the guide button: no input device. */
	is_keys = !rp->is_pad && hdev->dev_rsize == KEYS_RDESC_SIZE;
	ret = hid_hw_start(hdev, is_keys ?
			   HID_CONNECT_HIDRAW | HID_CONNECT_DRIVER :
			   HID_CONNECT_DEFAULT);
	if (ret)
		return ret;

	if (is_keys) {
		ret = hid_hw_open(hdev);
		if (ret) {
			hid_hw_stop(hdev);
			return ret;
		}
		hid_device_io_start(hdev);
	}

	if (rp->is_pad && rp->input) {
		spin_lock_irqsave(&rivalplay_lock, flags);
		list_add(&rp->node, &rivalplay_pads);
		spin_unlock_irqrestore(&rivalplay_lock, flags);
	}
	return 0;
}

static void rivalplay_remove(struct hid_device *hdev)
{
	struct rivalplay *rp = hid_get_drvdata(hdev);
	unsigned long flags;

	/* After this the other interface can no longer reach ->input. */
	spin_lock_irqsave(&rivalplay_lock, flags);
	list_del_init(&rp->node);
	spin_unlock_irqrestore(&rivalplay_lock, flags);

	if (!rp->is_pad && hdev->dev_rsize == KEYS_RDESC_SIZE)
		hid_hw_close(hdev);
	hid_hw_stop(hdev);
	cancel_delayed_work_sync(&rp->long_press);
}

static const struct hid_device_id rivalplay_devices[] = {
	{ HID_USB_DEVICE(0x0079, 0x181c) },
	{ }
};
MODULE_DEVICE_TABLE(hid, rivalplay_devices);

static struct hid_driver rivalplay_driver = {
	.name = "rivalplay",
	.id_table = rivalplay_devices,
	.report_fixup = rivalplay_report_fixup,
	.input_mapping = rivalplay_input_mapping,
	.input_configured = rivalplay_input_configured,
	.raw_event = rivalplay_raw_event,
	.probe = rivalplay_probe,
	.remove = rivalplay_remove,
};
module_hid_driver(rivalplay_driver);

MODULE_DESCRIPTION("HID driver for the RivalPlay wired controller in Android mode");
MODULE_LICENSE("GPL");
